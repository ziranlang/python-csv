#ifndef PYTHON_CSV_DIALECT_H
#define PYTHON_CSV_DIALECT_H

/* A reader or writer snapshots its dialect. Registering a new dialect with
 * the same name must not affect streams that are already in use. */
enum { MINIMAL, ALL, NONNUMERIC, NONE, STRINGS, NOTNULL };

static Value registry, error_type, standard;
static double field_limit;
static const char *const options[] = {
    "delimiter",        "quotechar",      "escapechar", "doublequote",
    "skipinitialspace", "lineterminator", "quoting",    "strict"};

/* The default is a new dialect per stream. It does not follow subsequent
 * registrations or removals of the named "excel" dialect. */
static Value default_dialect(void) {
  return zx_props("delimiter", ",", "quotechar", "\"", "escapechar", zx_null(),
                  "quoting", MINIMAL, "lineterminator", "\r\n", "doublequote",
                  zx_bool(1), "skipinitialspace", zx_bool(0), "strict", zx_bool(0));
}

static Value make_error(Value cls, Value args) {
  Value exc = zxv_call(cls, args);
  zx_set(exc, "kind", "Error");
  zx_set(exc, "$type", error_type);
  return exc;
}

/* Accessing the exception registry's types builds the whole hierarchy. A
 * successful reader doesn't need it unless its caller also imports Error. */
static Value csv_error(void) {
  if (!py_absent(error_type)) {
    return error_type;
  }
  Value errors = zxv_import("ziran/python/exception_registry.c", "registry");
  Value exception = zx_get(zx_get(errors, "types"), "Exception");
  error_type = zxv_bind(make_error, exception);
  zx_set(error_type, "__name__", "Error");
  zx_set(error_type, "kind", "Error");
  zx_set(error_type, "__module__", "_csv");
  zx_set(error_type, "__base__", exception);
  return error_type;
}

static void fail(Value message) {
  zxv_throw(zx_call(csv_error(), message));
}

static Value registered(Value name) {
  if (!zx_truth(zx_method(registry, "has", name))) {
    fail(zx("unknown dialect"));
  }
  return zx_method(registry, "get", name);
}

static void check_keywords(Value kw, Value consumed) {
  if (py_absent(kw)) {
    return;
  }
  Value keys = zxv_keys(kw);
  for (int i = 0; i < zx_length(keys); i++) {
    Value key = zx_get(keys, i);
    if (zx_equal(key, "dialect") || zxv_index(consumed, key, 0) >= 0) {
      continue;
    }
    int found = 0;
    for (int j = 0; j < 8; j++) {
      found |= zx_equal(key, options[j]);
    }
    if (!found) {
      py_throw_val(
          "TypeError",
          zx_join("this function got an unexpected keyword argument '", key, "'"));
    }
  }
}

static Value snapshot(Value source, Value kw) {
  if (zxv_is_string(source)) {
    source = registered(source);
  }
  Value result = zx_object();
  for (int i = 0; i < 8; i++) {
    const char *name = options[i];
    Value field = py_absent(kw) ? zx_undefined() : zx_get(kw, name);
    if (zx_equal(field, zx_undefined()) && !py_absent(source)) {
      field = zx_get(source, name);
    }
    if (zx_equal(field, zx_undefined())) {
      field = zx_get(standard, name);
    }
    if (i < 3 && !(i && zx_equal(field, zx_null()))) {
      if (!zxv_is_string(field)) {
        py_throw_val("TypeError", zx_join("\"", name, "\" must be string, not ",
                                          py_type_name(field)));
      }
      if (zx_length(py_string_characters(field)) != 1) {
        py_throw_val("TypeError",
                     zx_join("\"", name, "\" must be a 1-character string"));
      }
    }
    if (i == 3 || i == 4 || i == 7) {
      field = zx_bool(zx_truth(field));
    }
    zx_set(result, name, field);
  }
  Value mode = zx_get(result, "quoting");
  if (!zxv_is_number(mode) || py_is_float(mode)) {
    py_throw("TypeError", "\"quoting\" must be an integer");
  }
  if (zx_number(mode) < MINIMAL || zx_number(mode) > NOTNULL) {
    py_throw("TypeError", "bad \"quoting\" value");
  }
  if (py_absent(zx_get(result, "quotechar"))) {
    if (!py_absent(kw) && zx_equal(zx_get(kw, "quotechar"), zx_null()) &&
        zx_equal(zx_get(kw, "quoting"), zx_undefined())) {
      zx_set(result, "quoting", NONE);
    } else if (!zx_equal(mode, NONE)) {
      py_throw("TypeError", "quotechar must be set if quoting enabled");
    }
  }
  Value end = zx_get(result, "lineterminator");
  if (py_absent(end)) {
    py_throw("TypeError", "lineterminator must be set");
  }
  if (!zxv_is_string(end)) {
    py_throw("TypeError", "\"lineterminator\" must be a string");
  }
  for (int i = 0; i < 3; i++) {
    Value field = zx_get(result, options[i]);
    if (py_absent(field)) {
      continue;
    }
    if (zx_equal(field, "\r") || zx_equal(field, "\n") ||
        (i && zx_equal(field, " ") && zx_truth(zx_get(result, "skipinitialspace")))) {
      py_throw_val("ValueError", zx_join("bad ", options[i], " value"));
    }
    if (zxv_find(end, field, 0) >= 0) {
      py_throw_val("ValueError",
                   zx_join("bad ", options[i], " or lineterminator value"));
    }
  }
  Value delim = zx_get(result, "delimiter"), quote = zx_get(result, "quotechar"),
        escape = zx_get(result, "escapechar");
  if (zx_equal(delim, quote)) {
    py_throw("ValueError", "bad delimiter or quotechar value");
  }
  if (zx_equal(delim, escape)) {
    py_throw("ValueError", "bad delimiter or escapechar value");
  }
  if (!py_absent(escape) && zx_equal(escape, quote)) {
    py_throw("ValueError", "bad escapechar or quotechar value");
  }
  return result;
}

static Value make_dialect(Value context, Value args) {
  (void)args;
  Value cls = zx_get(context, "type");
  if (py_absent(zx_get(cls, "delimiter"))) {
    fail(zx("\"delimiter\" must be string, not NoneType"));
  }
  Value self = snapshot(cls, zx_null());
  zx_set(self, "$type", cls);
  return self;
}

static Value dialect_class(const char *name, Value base, Value values) {
  Value context = zx_object(), cls = zxv_bind(make_dialect, context);
  zx_set(context, "type", cls);
  zx_set(cls, "__name__", name);
  zx_set(cls, "__module__", "csv");
  if (!py_absent(base)) {
    zx_set(cls, "__base__", base);
  }
  for (int i = 0; i < 7; i++) {
    zx_set(cls, options[i], py_absent(values) ? zx_null() : zx_get(values, options[i]));
  }
  return cls;
}

static Value dialect_get(Value unused, Value args) {
  (void)unused;
  return registered(zx_get(args, 0));
}

static Value dialect_list(Value unused, Value args) {
  (void)unused;
  (void)args;
  return py_to_array(registry);
}

static Value dialect_register(Value unused, Value args) {
  (void)unused;
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value name = py_require_arg(args, n, 0, kw, NULL);
  if (!zxv_is_string(name)) {
    py_throw("TypeError", "dialect name must be a string");
  }
  check_keywords(kw, zx_array());
  Value source = py_arg(args, n, 1, kw, "dialect", standard);
  zx_method(registry, "set", name, snapshot(source, kw));
  return zx_null();
}

static Value dialect_unregister(Value unused, Value args) {
  (void)unused;
  Value name = zx_get(args, 0);
  registered(name);
  zx_method(registry, "delete", name);
  return zx_null();
}

static Value size_limit(Value unused, Value args) {
  (void)unused;
  Value previous = zx(field_limit);
  if (zx_length(args)) {
    Value limit = zx_get(args, 0);
    if (!zxv_is_number(limit) || py_is_float(limit)) {
      py_throw("TypeError", "limit must be an integer");
    }
    field_limit = zx_number(limit);
  }
  return previous;
}

#endif
