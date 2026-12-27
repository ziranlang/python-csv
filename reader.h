#ifndef PYTHON_CSV_READER_H
#define PYTHON_CSV_READER_H

static void append(Value items, Value item) {
  zx_set(items, zx_length(items), item);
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

static void finish_field(Value state, Value row, Value field, int quoted, int mode) {
  Value value = py_join(zx(""), field);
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

/* Each item from the input iterator ends a physical line. Only quoted fields
 * and escaped newlines continue into the next item. */
static Value read_row(Value state, Value args) {
  (void)args;
  Value spec = zx_get(state, "dialect"), delim = zx_get(spec, "delimiter"),
        quote = zx_get(spec, "quotechar"), escape = zx_get(spec, "escapechar");
  int mode = (int)zx_number(zx_get(spec, "quoting")),
      strict = zx_truth(zx_get(spec, "strict")),
      doubled = zx_truth(zx_get(spec, "doublequote")),
      skip = zx_truth(zx_get(spec, "skipinitialspace"));
  Value row = zx_array(), field = zx_array();
  int quoted = 0, inside = 0, after = 0, consumed = 0, ended = 0, escaped = 0;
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
    for (size_t pos = 0; pos < (size_t)zx_length(line);) {
      Value c = py_string_character(py_string_point(line, &pos));
      if (ended) {
        if (!newline(c)) {
          fail(zx("new-line character seen in unquoted field - do you need to open the "
                  "file with newline=''?"));
        }
        continue;
      }
      if (escaped) {
        escaped = newline(c) && !inside && pos == (size_t)zx_length(line);
      } else if (after && doubled && zx_equal(c, quote)) {
        inside = 1;
        after = 0;
      } else if (!inside && newline(c)) {
        ended = 1;
        continue;
      } else if (!inside && zx_equal(c, delim)) {
        finish_field(state, row, field, quoted, mode);
        field = zx_array();
        quoted = after = 0;
        continue;
      } else if (after && strict) {
        fail(zx_join("'", delim, "' expected after '", quote, "'"));
      } else if (zx_equal(c, escape)) {
        if (pos < (size_t)zx_length(line)) {
          escaped = 1;
          continue;
        }
        c = zx("\n");
        escaped = 1;
      } else if (mode != NONE && zx_equal(c, quote) &&
                 (inside || (!quoted && !zx_length(field)))) {
        quoted = 1;
        inside = !inside;
        after = !inside && doubled;
        continue;
      } else if (!inside && !quoted && !zx_length(field) && skip && zx_equal(c, " ")) {
        continue;
      } else {
        after = 0;
      }
      if (zx_length(field) >= field_limit) {
        fail(zx_join("field larger than field limit (", py_digits(field_limit), ")"));
      }
      append(field, c);
    }
    if (!inside && !escaped) {
      if (!zx_length(row) && !quoted && !zx_length(field) &&
          (!zx_length(line) || newline(zx_get(line, 0)))) {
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
  check_keywords(kw, zx_array());
  Value dialect = py_arg(args, n, 1, kw, "dialect", standard);
  return make_reader(context, lines, snapshot(dialect, kw));
}
#endif
