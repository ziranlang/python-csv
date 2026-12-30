#ifndef PYTHON_CSV_READER_H
#define PYTHON_CSV_READER_H

static void append(Value items, Value item) {
  zxv_append(items, item);
}

static int newline(Value c) {
  return zx_equal(c, "\n") || zx_equal(c, "\r");
}

static Value read_line(Value state) {
  Value lines = zx_get(state, "lines"), line;
  int index = (int)zx_number(zx_get(state, "line_num"));
  if (zxv_is_array(lines)) {
    if (index >= zx_length(lines)) {
      return zx_undefined();
    }
    line = zx_get(lines, index);
  } else if (!py_absent(zx_get(lines, "readline"))) {
    line = zxv_method0(lines, "readline");
    if (zx_equal(line, "")) {
      return zx_undefined();
    }
  } else {
    Value step = zxv_method0(lines, "next");
    if (zx_truth(zx_get(step, "done"))) {
      return zx_undefined();
    }
    line = zx_get(step, "value");
  }
  if (!zxv_is_string(line)) {
    fail(zx_join("iterator should return strings, not ", py_type_name(line),
                 " (the file should be opened in text mode)"));
  }
  zx_set(state, "line_num", index + 1);
  return line;
}

/* CSV converts unquoted fields with Python decimal syntax. Keep empty
 * values, hexadecimal strings and separators outside digit pairs distinct. */
static int decimal_digit(int c) {
  return c >= '0' && c <= '9';
}

static int decimal_field(Value value, double *result) {
  Value text = zxv_method0(py_strip(value), "toLowerCase");
  int length = (int)zx_length(text);
  if (!length) {
    return 0;
  }
  int first = (int)zxv_char_code(text, 0);
  Value unsigned_text =
      (first == '+' || first == '-') ? zxv_units(text, 1, length - 1) : text;
  if (zx_equal(unsigned_text, "inf") || zx_equal(unsigned_text, "infinity")) {
    *result = first == '-' ? -INFINITY : INFINITY;
    return 1;
  }
  if (zx_equal(unsigned_text, "nan")) {
    *result = NAN;
    return 1;
  }
  int separators = 0;
  for (int i = 0; i < length; i++) {
    int c = (int)zxv_char_code(text, i);
    if (c == '_') {
      if (!i || i + 1 >= length || !decimal_digit((int)zxv_char_code(text, i - 1)) ||
          !decimal_digit((int)zxv_char_code(text, i + 1))) {
        return 0;
      }
      separators = 1;
    } else if (!decimal_digit(c) && c != '+' && c != '-' && c != '.' && c != 'e') {
      return 0;
    }
  }
  if (separators) {
    text = zxv_replace_all(text, zx("_"), zx(""));
  }
  *result = zx_number(text);
  return !isnan(*result);
}

/* A contiguous field is already its final string. Only escaped quotes or
 * continued lines need a list of spans to join. */
static Value add_span(Value field, Value span) {
  if (zxv_is_array(field)) {
    zxv_append(field, span);
    return field;
  }
  return zx_length(field) ? zx_list(field, span) : span;
}

static void finish_field(Value state, Value row, Value field, int quoted, int mode) {
  Value value = zxv_is_array(field) ? zxv_join_items(field, zx("")) : field;
  if (!quoted) {
    if (!zx_length(value) && (mode == STRINGS || mode == NOTNULL)) {
      value = zx_null();
    } else if (zx_length(value) && (mode == STRINGS || mode == NONNUMERIC)) {
      double number;
      if (!decimal_field(value, &number)) {
        py_throw_val("ValueError",
                     zx_join("could not convert string to float: '", value, "'"));
      }
      value = py_float(state, number);
    }
  }
  append(row, value);
}

/* Compare code points but slice the original UTF-16 units. A missing option
 * cannot collide with a real character, including NUL or a lone surrogate. */
static unsigned option_point(Value option) {
  size_t pos = 0;
  return py_absent(option) ? 0x110000 : py_string_point(option, &pos);
}

/* Each item from the input iterator ends a physical line. Only quoted fields
 * and escaped newlines continue into the next item. Collect consecutive text
 * in spans, counting characters independently for field_size_limit(). */
static Value read_row(Value state, Value args) {
  (void)args;
  Value spec = zx_get(state, "dialect"), delim = zx_get(spec, "delimiter"),
        quote = zx_get(spec, "quotechar");
  unsigned delimiter = option_point(delim), quotation = option_point(quote),
           escape = option_point(zx_get(spec, "escapechar"));
  int mode = (int)zx_number(zx_get(spec, "quoting")),
      strict = zx_truth(zx_get(spec, "strict")),
      doubled = zx_truth(zx_get(spec, "doublequote")),
      skip = zx_truth(zx_get(spec, "skipinitialspace"));
  Value row = zx_array(), field = zx("");
  int quoted = 0, inside = 0, after = 0, consumed = 0, ended = 0, escaped = 0;
  size_t count = 0;
  for (;;) {
    Value line = read_line(state);
    if (py_absent(line)) {
      if (!consumed) {
        return zx_props("done", zx_bool(1));
      }
      if (strict) {
        fail(zx("unexpected end of data"));
      }
      break;
    }
    consumed = 1;
    escaped = 0;
    size_t begin = 0, length = (size_t)zx_length(line);
    for (size_t pos = 0; pos < length;) {
      size_t at = pos;
      unsigned c = py_string_point(line, &pos);
      int line_break = c == '\n' || c == '\r';
      if (ended) {
        if (!line_break) {
          fail(zx("new-line character seen in unquoted field - do you need to open the "
                  "file with newline=''?"));
        }
        continue;
      }
      if (escaped) {
        escaped = line_break && !inside && pos == length;
      } else if (after && doubled && c == quotation) {
        inside = 1;
        after = 0;
      } else if (!inside && (line_break || c == delimiter)) {
        if (at > begin) {
          field = add_span(field, zxv_units(line, begin, at - begin));
        }
        begin = pos;
        if (line_break) {
          ended = 1;
          continue;
        }
        finish_field(state, row, field, quoted, mode);
        field = zx("");
        count = 0;
        quoted = after = 0;
        continue;
      } else if (after) {
        if (strict) {
          fail(zx_join("'", delim, "' expected after '", quote, "'"));
        }
        /* The first character after a closing quote is literal in permissive
         * mode, even when it would normally introduce an escape. */
        after = 0;
      } else if (c == escape ||
                 (mode != NONE && c == quotation && (inside || (!quoted && !count)))) {
        if (at > begin) {
          field = add_span(field, zxv_units(line, begin, at - begin));
        }
        begin = pos;
        if (c == quotation) {
          quoted = 1;
          inside = !inside;
          after = !inside && doubled;
          continue;
        }
        escaped = 1;
        if (pos < length) {
          continue;
        }
        field = add_span(field, zx("\n"));
      } else if (!inside && !quoted && !count && skip && c == ' ') {
        begin = pos;
        continue;
      }
      if (count >= field_limit) {
        fail(zx_join("field larger than field limit (", py_digits(field_limit), ")"));
      }
      count++;
    }
    if (!ended && begin < length) {
      field = add_span(field, zxv_units(line, begin, length - begin));
    }
    if (!inside && !escaped) {
      if (!zx_length(row) && !quoted && !count &&
          (!length || newline(zx_get(line, 0)))) {
        return zx_props("done", zx_bool(0), "value", row);
      }
      break;
    }
  }
  finish_field(state, row, field, quoted, mode);
  return zx_props("done", zx_bool(0), "value", row);
}

static Value make_reader(Value context, Value lines, Value spec) {
  if (py_absent(lines)) {
    py_throw("TypeError", "expected iterable");
  }
  if (!zxv_is_array(lines) && py_absent(zx_get(lines, "readline")) &&
      py_absent(zx_get(lines, "next"))) {
    lines = py_absent(zx_get(lines, "__iter__")) ? py_to_array(lines)
                                                 : zxv_method0(lines, "__iter__");
  }
  Value state = zx_props("lines", lines, "dialect", spec, "line_num", zx(0), "$float",
                         py_numeric_factory(context));
  zx_set(state, "next", zxv_bind(read_row, state));
  return state;
}

static Value reader(Value context, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value lines = py_require_arg(args, n, 0, kw, NULL);
  if (n == 1 && py_absent(kw)) {
    return make_reader(context, lines, default_dialect());
  }
  check_keywords(kw, zx_array());
  Value dialect = py_arg(args, n, 1, kw, "dialect", standard);
  return make_reader(context, lines, snapshot(dialect, kw));
}
#endif
