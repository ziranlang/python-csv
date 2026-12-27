#ifndef PYTHON_CSV_SNIFFER_H
#define PYTHON_CSV_SNIFFER_H

static Value dialect_base;

static int candidate(int c, Value allowed) {
  return c >= 0 && c != '\n' && c != '\'' && c != '"' && c != '_' &&
         !(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z') &&
         !(c >= 'A' && c <= 'Z') &&
         (py_absent(allowed) || zxv_find(allowed, zxv_char(c), 0) >= 0);
}

/* Look for fields bounded by matching quotes, trying separators on both
 * sides before considering a field at either edge of a record. */
static int quoted_separator(Value sample, Value allowed, int *quote, int *skip) {
  int n = (int)zx_length(sample);
  for (int pattern = 0; pattern < 4; pattern++) {
    int hits[128] = {0}, spaces = 0, best = -1, singles = 0, doubles = 0;
    for (int i = 0; i < n; i++) {
      int q = (int)zxv_char_code(sample, i);
      if (q != '\'' && q != '"') {
        continue;
      }
      int left = i ? (int)zxv_char_code(sample, i - 1) : '\n', space = 0;
      if (left == ' ' && i > 1 &&
          candidate((int)zxv_char_code(sample, i - 2), allowed)) {
        left = (int)zxv_char_code(sample, i - 2);
        space = 1;
      }
      if (pattern == 1 || pattern == 3) {
        if (left != '\n') {
          continue;
        }
      } else if (!candidate(left, allowed)) {
        continue;
      }
      for (int j = i + 1; j < n; j++) {
        if (zxv_char_code(sample, j) != q) {
          continue;
        }
        int right = j + 1 < n ? (int)zxv_char_code(sample, j + 1) : '\n';
        if ((!pattern && left != right) ||
            (pattern == 1 && !candidate(right, allowed)) ||
            (pattern >= 2 && right != '\n')) {
          continue;
        }
        int sep = pattern == 1 ? right : left;
        if (pattern == 1) {
          space = j + 2 < n && zxv_char_code(sample, j + 2) == ' ';
        }
        if (q == '\'') {
          singles++;
        } else {
          doubles++;
        }
        if (pattern != 3 && sep >= 0 && sep < 128) {
          hits[sep]++;
          if (best < 0 || hits[sep] > hits[best]) {
            best = sep;
          }
          spaces += space;
        }
        i = j + 1;
        break;
      }
    }
    if (singles || doubles) {
      *quote = singles > doubles ? '\'' : '"';
      *skip = best >= 0 && hits[best] == spaces;
      return best;
    }
  }
  return -1;
}

/* In a sample of at most ten records, even one outlier reduces the
 * adjusted frequency below 90%. Use the first window and break ties
 * using Sniffer.preferred. */
static int frequent_separator(Value self, Value lines, Value allowed, int *skip) {
  int counts[127][10] = {{0}}, total = 0, first = -1;
  for (int i = 0; i < zx_length(lines) && total < 10; i++) {
    Value line = zx_get(lines, i);
    if (!zx_length(line)) {
      continue;
    }
    if (first < 0) {
      first = i;
    }
    for (int j = 0; j < zx_length(line); j++) {
      int c = (int)zxv_char_code(line, j);
      if (c >= 0 && c < 127) {
        counts[c][total]++;
      }
    }
    total++;
  }
  if (!total) {
    return -1;
  }
  int best = -1, priority = 0, maximum = 0;
  Value preferred = zx_get(self, "preferred");
  for (int c = 0; c < 127; c++) {
    int count = counts[c][0];
    if (!count || (!py_absent(allowed) && zxv_find(allowed, zxv_char(c), 0) < 0)) {
      continue;
    }
    int matches = 1;
    for (int i = 1; i < total; i++) {
      matches += counts[c][i] == count;
    }
    if (matches != total) {
      continue;
    }
    int index = (int)zxv_index(preferred, zxv_char(c), 0);
    int rank = index < 0 ? 0 : (int)zx_length(preferred) - index;
    if (best < 0 || rank > priority || (rank == priority && count >= maximum)) {
      priority = rank;
      maximum = count;
      best = c;
    }
  }
  if (best >= 0) {
    Value line = zx_get(lines, first);
    *skip = 1;
    for (int j = 0; j < zx_length(line); j++) {
      if (zxv_char_code(line, j) == best &&
          (j + 1 == zx_length(line) || zxv_char_code(line, j + 1) != ' ')) {
        *skip = 0;
      }
    }
  }
  return best;
}

static Value sniff_sample(Value self, Value sample, Value allowed) {
  int quote = '"', skip = 0;
  int sep = quoted_separator(sample, allowed, &quote, &skip);
  if (sep < 0) {
    sep = frequent_separator(self, zxv_split(sample, zx("\n")), allowed, &skip);
  }
  if (sep < 0) {
    fail(zx("Could not determine delimiter"));
  }
  int count = 0, doubled = 0;
  for (int i = 0; i < zx_length(sample); i++) {
    int c = (int)zxv_char_code(sample, i);
    if (c == sep || c == '\n') {
      count = 0;
    } else if (c == quote && ++count >= 3) {
      doubled = 1;
    }
  }
  Value spec =
      zx_props("delimiter", zxv_char(sep), "quotechar", zxv_char(quote),
               "skipinitialspace", zx_bool(skip), "doublequote", zx_bool(doubled));
  Value cls = dialect_class("dialect", dialect_base, snapshot(standard, spec));
  zx_set(cls, "_name", "sniffed");
  return cls;
}

static Value sniff(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw), index = py_absent(self) ? 1 : 0;
  Value sample = py_require_arg(args, n, index, kw, "sample");
  return sniff_sample(instance(self, args), sample,
                      py_arg(args, n, index + 1, kw, "delimiters", zx_null()));
}

/* Numeric columns vote by conversion. Text columns vote by code-point length. */
static int column_type(Value cell) {
  Value text = py_strip(cell);
  double number;
  if (decimal_field(text, &number)) {
    return -1;
  }
  int length = (int)zx_length(text);
  if (length > 1 && zxv_char_code(text, 0) == '(' &&
      zxv_char_code(text, length - 1) == ')') {
    text = py_strip(zxv_units(text, 1, length - 2));
    length = (int)zx_length(text);
    if (decimal_field(text, &number)) {
      return -1;
    }
  }
  if (length && (zxv_char_code(text, length - 1) == 'j' ||
                 zxv_char_code(text, length - 1) == 'J')) {
    int split = 0;
    for (int i = 1; i < length - 1; i++) {
      int c = (int)zxv_char_code(text, i), prev = (int)zxv_char_code(text, i - 1);
      if ((c == '+' || c == '-') && prev != 'e' && prev != 'E') {
        split = i;
      }
    }
    Value imaginary = zxv_units(text, split, length - 1 - split);
    if ((!split || decimal_field(zxv_units(text, 0, split), &number)) &&
        (!zx_length(imaginary) || zx_equal(imaginary, "+") ||
         zx_equal(imaginary, "-") || decimal_field(imaginary, &number))) {
      return -1;
    }
  }
  return (int)zx_length(py_string_characters(cell));
}

static Value has_header(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  Value sample = py_require_arg(args, n, py_absent(self) ? 1 : 0, kw, "sample");
  Value dialect = sniff_sample(instance(self, args), sample, zx_null());
  Value lines = zxv_split(sample, zx("\n"));
  Value source = make_reader(zx_null(), lines, snapshot(dialect, zx_null()));
  Value header = zx_get(read_row(source, zx_null()), "value"), types = zx_array();
  for (int i = 0; i < zx_length(header); i++) {
    append(types, zx(-2));
  }
  for (int i = 0; i < 21; i++) {
    Value step = read_row(source, zx_null());
    if (zx_truth(zx_get(step, "done"))) {
      break;
    }
    Value row = zx_get(step, "value");
    if (zx_length(row) != zx_length(header)) {
      continue;
    }
    for (int j = 0; j < zx_length(header); j++) {
      int previous = (int)zx_number(zx_get(types, j)),
          type = column_type(zx_get(row, j));
      if (previous == -2) {
        zx_set(types, j, type);
      } else if (previous != type) {
        zx_set(types, j, -3);
      }
    }
  }
  int score = 0;
  for (int i = 0; i < zx_length(header); i++) {
    int type = (int)zx_number(zx_get(types, i));
    if (type == -3) {
      continue;
    }
    Value cell = zx_get(header, i);
    int same = type == -1 ? column_type(cell) == -1
                          : type == zx_length(py_string_characters(cell));
    score += same ? -1 : 1;
  }
  return zx_bool(score > 0);
}

static void sniff_methods(Value target, Value self) {
  zx_set(target, "sniff", zxv_bind(sniff, self));
  zx_set(target, "has_header", zxv_bind(has_header, self));
}

static Value sniffer(Value context, Value args) {
  (void)args;
  Value self = zx_props("$type", zx_get(context, "type"), "preferred",
                        zx_list(",", "\t", ";", " ", ":"));
  sniff_methods(self, self);
  return self;
}

static Value sniffer_class(void) {
  Value context = zx_object(), cls = zxv_bind(sniffer, context);
  zx_set(context, "type", cls);
  zx_set(cls, "__name__", "Sniffer");
  zx_set(cls, "__module__", "csv");
  sniff_methods(cls, zx_null());
  return cls;
}
#endif
