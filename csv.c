/* Read one logical CSV record at a time. Keep line boundaries supplied by the
   caller, including embedded CR/LF in quoted fields. */
#include "../python/py_common.h"
#include "../python/py_text.h"
#include <zx.h>
#include "dialect.h"

#include "reader.h"
#include "writer.h"
#include "mappings.h"
#include "sniffer.h"

static Value python_numeric(Value unused, Value args) {
  (void)unused;
  Value context = py_numeric_context(zx_get(args, 0), zx_null());
  return zx_props("reader", zxv_bind(reader, context), "DictReader",
                  reader_class(context));
}

static void zx_module_init(void) {
  field_limit = 131072;
  Value exception =
      zx_get(zxv_import("ziran/python/exceptions.c", "types"), "Exception");
  error_type = zxv_bind(make_error, exception);
  zx_set(error_type, "__name__", "Error");
  zx_set(error_type, "kind", "Error");
  zx_set(error_type, "__module__", "_csv");
  zx_set(error_type, "__base__", exception);
  registry = zxv_new_map(zx_array());
  standard = zx_props("delimiter", ",", "quotechar", "\"", "escapechar", zx_null(),
                      "quoting", MINIMAL, "lineterminator", "\r\n", "doublequote",
                      zx_bool(1), "skipinitialspace", zx_bool(0), "strict", zx_bool(0));
  zx_method(registry, "set", "excel", standard);
  Value tab = snapshot(standard, zx_props("delimiter", "\t"));
  Value unix_style =
      snapshot(standard, zx_props("lineterminator", "\n", "quoting", ALL));
  zx_method(registry, "set", "excel-tab", tab);
  zx_method(registry, "set", "unix", unix_style);
  Value base = dialect_class("Dialect", zx_null(), zx_null());
  dialect_base = base;
  Value excel = dialect_class("excel", base, standard);
  zxv_export("Error", error_type);
  zxv_export("Dialect", base);
  zxv_export("excel", excel);
  zxv_export("excel_tab", dialect_class("excel_tab", excel, tab));
  zxv_export("unix_dialect", dialect_class("unix_dialect", base, unix_style));
  zxv_export("QUOTE_MINIMAL", zx(MINIMAL));
  zxv_export("QUOTE_ALL", zx(ALL));
  zxv_export("QUOTE_NONNUMERIC", zx(NONNUMERIC));
  zxv_export("QUOTE_NONE", zx(NONE));
  zxv_export("QUOTE_STRINGS", zx(STRINGS));
  zxv_export("QUOTE_NOTNULL", zx(NOTNULL));
  zxv_export("get_dialect", zxv_bind(dialect_get, zx_null()));
  zxv_export("list_dialects", zxv_bind(dialect_list, zx_null()));
  zxv_export("register_dialect", zxv_bind(dialect_register, zx_null()));
  zxv_export("unregister_dialect", zxv_bind(dialect_unregister, zx_null()));
  zxv_export("field_size_limit", zxv_bind(size_limit, zx_null()));

  zxv_export("_python_numeric", zxv_bind(python_numeric, zx_null()));
  zxv_export("Sniffer", sniffer_class());
  zxv_export("DictReader", reader_class(zx_object()));
  zxv_export("DictWriter", writer_class());
  zxv_export("writer", zxv_bind(writer, zx_null()));
  zxv_export("reader", zxv_bind(reader, zx_null()));
}
