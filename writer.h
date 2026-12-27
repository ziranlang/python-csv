#ifndef PYTHON_CSV_WRITER_H
#define PYTHON_CSV_WRITER_H

static Value field_text(Value item) {
  if (zx_equal(item, zx_null())) {
    return zx("");
  }
  if (zxv_is_string(item)) {
    return item;
  }
  if (zx_equal(zxv_typeof(item), "boolean")) {
    return zx_truth(item) ? zx("True") : zx("False");
  }
  if (py_is_real(item)) {
    return py_number_repr(item);
  }
  if (!py_absent(zx_get(item, "__str__"))) {
    return zxv_method0(item, "__str__");
  }
  return zxv_to_string(item);
}

static Value encode_field(Value spec, Value item, int single) {
  Value delimiter = zx_get(spec, "delimiter"), quote = zx_get(spec, "quotechar"),
        escape = zx_get(spec, "escapechar");
  Value end = zx_get(spec, "lineterminator"), text = field_text(item),
        parts = zx_array();
  int mode = (int)zx_number(zx_get(spec, "quoting"));
  int quoted = mode == ALL || (mode == NONNUMERIC && !py_is_real(item)) ||
               (mode == STRINGS && zxv_is_string(item)) ||
               (mode == NOTNULL && !zx_equal(item, zx_null()));
  if (!zx_length(text) && !quoted &&
      (single ||
       (zx_equal(delimiter, " ") && zx_truth(zx_get(spec, "skipinitialspace"))))) {
    if (mode == NONE ||
        ((mode == STRINGS || mode == NOTNULL) && zx_equal(item, zx_null()))) {
      fail(single ? zx("single empty field record must be quoted")
                  : zx("empty field must be quoted if delimiter is a space and "
                       "skipinitialspace is true"));
    }
    quoted = 1;
  }
  for (size_t pos = 0; pos < (size_t)zx_length(text);) {
    Value c = py_string_character(py_string_point(text, &pos));
    int protect = zx_equal(c, escape);
    if (zx_equal(c, quote)) {
      if (mode == NONE || !zx_truth(zx_get(spec, "doublequote"))) {
        protect = 1;
      } else {
        quoted = 1;
        append(parts, quote);
      }
    } else if (zx_equal(c, delimiter) || newline(c) || zxv_find(end, c, 0) >= 0) {
      if (mode == NONE) {
        protect = 1;
      } else {
        quoted = 1;
      }
    }
    if (protect) {
      if (py_absent(escape)) {
        fail(zx("need to escape, but no escapechar set"));
      }
      append(parts, escape);
    }
    append(parts, c);
  }
  Value encoded = py_join(zx(""), parts);
  return quoted ? zx_join(quote, encoded, quote) : encoded;
}

static Value write_values(Value self, Value values) {
  Value spec = zx_get(self, "dialect"), fields = zx_array();
  /* The shared CSV formatter owns standard minimal quoting. Python dialects
   * add escapes, custom terminators and type-dependent quoting. */
  Value delimiter = zx_get(spec, "delimiter"), end = zx_get(spec, "lineterminator");
  if (zx_equal(zx_get(spec, "quoting"), MINIMAL) && zx_length(delimiter) == 1 &&
      zx_equal(zx_get(spec, "quotechar"), "\"") &&
      py_absent(zx_get(spec, "escapechar")) && zx_truth(zx_get(spec, "doublequote")) &&
      !zx_truth(zx_get(spec, "skipinitialspace")) &&
      (zx_equal(end, "\r\n") || zx_equal(end, "\n"))) {
    for (int i = 0; i < zx_length(values); i++) {
      append(fields, field_text(zx_get(values, i)));
    }
    Value text = zx_length(fields) == 1 && !zx_length(zx_get(fields, 0))
                     ? zx("\"\"")
                     : zxv_call2(zxv_import("ziran/csv/csv.c", "zx_csv_format"),
                                 zx_list(fields), delimiter);
    return zx_call(zx_get(self, "write"), zxv_concat(text, end));
  }
  for (int i = 0; i < zx_length(values); i++) {
    append(fields, encode_field(spec, zx_get(values, i), zx_length(values) == 1));
  }
  Value record = zxv_concat(py_join(zx_get(spec, "delimiter"), fields),
                            zx_get(spec, "lineterminator"));
  return zx_call(zx_get(self, "write"), record);
}

static Value write_row(Value self, Value args) {
  return write_values(self, py_to_array(zx_get(args, 0)));
}

static Value write_rows(Value self, Value args) {
  Value rows = zx_get(args, 0);
  if (!py_absent(zx_get(rows, "next"))) {
    for (;;) {
      Value step = zxv_method0(rows, "next");
      if (zx_truth(zx_get(step, "done"))) {
        break;
      }
      zx_method(self, "writerow", zx_get(step, "value"));
    }
  } else {
    rows = py_to_array(rows);
    for (int i = 0; i < zx_length(rows); i++) {
      zx_method(self, "writerow", zx_get(rows, i));
    }
  }
  return zx_null();
}

static Value make_writer(Value file, Value spec) {
  if (py_absent(file) || !zx_equal(zxv_typeof(zx_get(file, "write")), "function")) {
    py_throw("TypeError", "argument 1 must have a \"write\" method");
  }
  Value self = zx_props("dialect", spec, "write", zx_get(file, "write"));
  zx_set(self, "writerow", zxv_bind(write_row, self));
  zx_set(self, "writerows", zxv_bind(write_rows, self));
  return self;
}

static Value writer(Value unused, Value args) {
  (void)unused;
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value file = py_require_arg(args, n, 0, kw, NULL);
  check_keywords(kw, zx_array());
  Value dialect = py_arg(args, n, 1, kw, "dialect", standard);
  return make_writer(file, snapshot(dialect, kw));
}
#endif
