#ifndef PYTHON_CSV_MAPPINGS_H
#define PYTHON_CSV_MAPPINGS_H

/* Class attributes and bound methods share the same implementation. */
static Value instance(Value self, Value args) {
  return py_absent(self) ? zx_get(args, 0) : self;
}

static Value get_names(Value self, Value args) {
  self = instance(self, args);
  Value source = zx_get(self, "reader"), names = zx_get(self, "_fieldnames");
  if (py_absent(names)) {
    Value step = read_row(source, zx_null());
    if (!zx_truth(zx_get(step, "done"))) {
      names = zx_get(step, "value");
      zx_set(self, "_fieldnames", names);
    }
  }
  zx_set(self, "line_num", zx_get(source, "line_num"));
  return names;
}

static Value set_names(Value self, Value args) {
  zx_set(instance(self, args), "_fieldnames", zx_get(args, py_absent(self) ? 1 : 0));
  return zx_null();
}

static Value next_dict(Value self, Value args) {
  Value source = zx_get(self, "reader");
  if (zx_equal(zx_get(self, "line_num"), 0)) {
    get_names(self, args);
  }
  Value row;
  for (;;) {
    Value step = read_row(source, args);
    if (zx_truth(zx_get(step, "done"))) {
      return step;
    }
    row = zx_get(step, "value");
    if (zx_length(row)) {
      break;
    }
  }
  Value names = get_names(self, args), result = zxv_new_map(zx_array());
  for (int i = 0; i < zx_length(names); i++) {
    zx_method(result, "set", zx_get(names, i),
              i < zx_length(row) ? zx_get(row, i) : zx_get(self, "restval"));
  }
  if (zx_length(row) > zx_length(names)) {
    Value extra = zx_array();
    for (int i = (int)zx_length(names); i < zx_length(row); i++) {
      append(extra, zx_get(row, i));
    }
    zx_method(result, "set", zx_get(self, "restkey"), extra);
  }
  return zx_props("done", zx_bool(0), "value", result);
}

static Value mapping_reader(Value context, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  check_keywords(kw, zx_list("f", "fieldnames", "restkey", "restval"));
  Value lines = py_require_arg(args, n, 0, kw, "f");
  Value names = py_arg(args, n, 1, kw, "fieldnames", zx_null());
  if (!py_absent(names) && !py_absent(zx_get(names, "next"))) {
    names = py_to_array(names);
  }
  Value dialect = py_arg(args, n, 4, kw, "dialect", zx("excel"));
  Value source = make_reader(context, lines, snapshot(dialect, kw));
  Value self = zx_props("$type", zx_get(context, "type"), "reader", source, "line_num",
                        0, "dialect", dialect, "_fieldnames", names, "restkey",
                        py_arg(args, n, 2, kw, "restkey", zx_null()), "restval",
                        py_arg(args, n, 3, kw, "restval", zx_null()));
  zxv_define_property(
      self, zx("fieldnames"),
      zx_props("get", zxv_bind(get_names, self), "set", zxv_bind(set_names, self)));
  zx_set(self, "next", zxv_bind(next_dict, self));
  return self;
}

static Value reader_class(Value context) {
  Value cls = zxv_bind(mapping_reader, context);
  zx_set(context, "type", cls);
  zx_set(cls, "__name__", "DictReader");
  zx_set(cls, "__module__", "csv");
  zx_set(cls, "fieldnames",
         zx_props("__get__", zxv_bind(get_names, zx_null()), "__set__",
                  zxv_bind(set_names, zx_null())));
  return cls;
}

static Value write_header(Value self, Value args) {
  self = instance(self, args);
  return write_values(zx_get(self, "writer"), py_to_array(zx_get(self, "fieldnames")));
}

static Value write_dict(Value self, Value args) {
  Value data = zx_get(args, py_absent(self) ? 1 : 0);
  self = instance(self, args);
  Value names = zx_get(self, "fieldnames"), values = zx_array();
  if (zx_equal(zx_get(self, "extrasaction"), "raise")) {
    Value keys = py_to_array(data), wrong = zx_array();
    for (int i = 0; i < zx_length(keys); i++) {
      Value key = zx_get(keys, i);
      if (zxv_index(names, key, 0) < 0) {
        append(wrong, zxv_is_string(key) ? zx_join("'", key, "'") : field_text(key));
      }
    }
    if (zx_length(wrong)) {
      py_throw_val("ValueError", zx_join("dict contains fields not in fieldnames: ",
                                         py_join(zx(", "), wrong)));
    }
  }
  for (int i = 0; i < zx_length(names); i++) {
    Value key = zx_get(names, i);
    append(values, zx_truth(zx_method(data, "has", key)) ? zx_method(data, "get", key)
                                                         : zx_get(self, "restval"));
  }
  return write_values(zx_get(self, "writer"), values);
}

static Value write_dicts(Value self, Value args) {
  return write_rows(instance(self, args),
                    zx_list(zx_get(args, py_absent(self) ? 1 : 0)));
}

static void writer_methods(Value target, Value self) {
  zx_set(target, "writeheader", zxv_bind(write_header, self));
  zx_set(target, "writerow", zxv_bind(write_dict, self));
  zx_set(target, "writerows", zxv_bind(write_dicts, self));
}

static Value mapping_writer(Value context, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  check_keywords(kw, zx_list("f", "fieldnames", "restval", "extrasaction"));
  Value file = py_require_arg(args, n, 0, kw, "f"),
        names = py_require_arg(args, n, 1, kw, "fieldnames");
  if (!py_absent(names) && !py_absent(zx_get(names, "next"))) {
    names = py_to_array(names);
  }
  Value dialect = py_arg(args, n, 4, kw, "dialect", zx("excel"));
  Value action =
      zxv_method0(py_arg(args, n, 3, kw, "extrasaction", zx("raise")), "toLowerCase");
  if (!zx_equal(action, "ignore") && !zx_equal(action, "raise")) {
    py_throw_val("ValueError",
                 zx_join("extrasaction (", action, ") must be 'raise' or 'ignore'"));
  }
  Value self =
      zx_props("$type", zx_get(context, "type"), "fieldnames", names, "extrasaction",
               action, "restval", py_arg(args, n, 2, kw, "restval", zx("")), "writer",
               make_writer(file, snapshot(dialect, kw)));
  writer_methods(self, self);
  return self;
}

static Value writer_class(void) {
  Value context = zx_object(), cls = zxv_bind(mapping_writer, context);
  zx_set(context, "type", cls);
  zx_set(cls, "__name__", "DictWriter");
  zx_set(cls, "__module__", "csv");
  writer_methods(cls, zx_null());
  return cls;
}
#endif
