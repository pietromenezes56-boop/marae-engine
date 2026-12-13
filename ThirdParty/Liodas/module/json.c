// Built-in "json" module: Json.parse(text) and Json.stringify(value).
//
// Implemented against the internal VM API (this file is linked into the
// host, like worker.c), so parsed values are real Liodas objects — no
// intermediate DOM.

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "liodas.h"
#include "liodas_value.h"
#include "liodas_vm.h"

// Recursion depth limits, matching typical JSON libraries.
#define JSON_MAX_DEPTH 200

typedef struct
{
  LiodasVM* vm;
  const char* start;
  const char* cur;
  const char* end;
  int depth;
  bool failed;
} JsonParser;

static void jsonFail(JsonParser* p, const char* msg)
{
  if (p->failed) return;
  p->failed = true;
  char buf[256];
  snprintf(buf, sizeof(buf), "JSON error at byte %d: %s.",
           (int)(p->cur - p->start), msg);
  p->vm->fiber->error = liodasNewString(p->vm, buf);
}

static void skipWs(JsonParser* p)
{
  while (p->cur < p->end &&
         (*p->cur == ' ' || *p->cur == '\t' || *p->cur == '\n' ||
          *p->cur == '\r'))
  {
    p->cur++;
  }
}

static bool consume(JsonParser* p, char c)
{
  skipWs(p);
  if (p->cur < p->end && *p->cur == c)
  {
    p->cur++;
    return true;
  }
  return false;
}

static Value parseValue(JsonParser* p);

// Parses a JSON string starting at the opening quote. Returns a Liodas
// string Value, or NULL_VAL on failure.
static Value parseString(JsonParser* p)
{
  // p->cur points at '"'.
  p->cur++;

  // First pass is avoided: grow a buffer as we go.
  size_t capacity = 32;
  size_t length = 0;
  char* buffer = (char*)malloc(capacity);
  if (buffer == NULL) return NULL_VAL;

  while (p->cur < p->end)
  {
    unsigned char c = (unsigned char)*p->cur;

    if (c == '"')
    {
      p->cur++;
      Value result = liodasNewStringLength(p->vm, buffer, length);
      free(buffer);
      return result;
    }

    if (c == '\\')
    {
      p->cur++;
      if (p->cur >= p->end) break;
      char esc = *p->cur++;
      switch (esc)
      {
        case '"':  c = '"';  break;
        case '\\': c = '\\'; break;
        case '/':  c = '/';  break;
        case 'b':  c = '\b'; break;
        case 'f':  c = '\f'; break;
        case 'n':  c = '\n'; break;
        case 'r':  c = '\r'; break;
        case 't':  c = '\t'; break;
        case 'u':
        {
          // \uXXXX — decode to UTF-8. Surrogate pairs are combined.
          if (p->end - p->cur < 4)
          {
            free(buffer);
            jsonFail(p, "bad unicode escape");
            return NULL_VAL;
          }
          unsigned cp = 0;
          for (int i = 0; i < 4; i++)
          {
            char h = *p->cur++;
            cp <<= 4;
            if (h >= '0' && h <= '9') cp += h - '0';
            else if (h >= 'a' && h <= 'f') cp += h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') cp += h - 'A' + 10;
            else
            {
              free(buffer);
              jsonFail(p, "bad unicode escape");
              return NULL_VAL;
            }
          }

          // High surrogate: expect a low surrogate pair.
          if (cp >= 0xD800 && cp <= 0xDBFF)
          {
            if (p->end - p->cur < 6 || p->cur[0] != '\\' || p->cur[1] != 'u')
            {
              free(buffer);
              jsonFail(p, "unpaired surrogate");
              return NULL_VAL;
            }
            p->cur += 2;
            unsigned lo = 0;
            for (int i = 0; i < 4; i++)
            {
              char h = *p->cur++;
              lo <<= 4;
              if (h >= '0' && h <= '9') lo += h - '0';
              else if (h >= 'a' && h <= 'f') lo += h - 'a' + 10;
              else if (h >= 'A' && h <= 'F') lo += h - 'A' + 10;
              else
              {
                free(buffer);
                jsonFail(p, "bad unicode escape");
                return NULL_VAL;
              }
            }
            if (lo < 0xDC00 || lo > 0xDFFF)
            {
              free(buffer);
              jsonFail(p, "unpaired surrogate");
              return NULL_VAL;
            }
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          }
          else if (cp >= 0xDC00 && cp <= 0xDFFF)
          {
            free(buffer);
            jsonFail(p, "unpaired surrogate");
            return NULL_VAL;
          }

          // Encode code point as UTF-8.
          char utf8[4];
          int n;
          if (cp < 0x80) { utf8[0] = (char)cp; n = 1; }
          else if (cp < 0x800)
          {
            utf8[0] = (char)(0xC0 | (cp >> 6));
            utf8[1] = (char)(0x80 | (cp & 0x3F));
            n = 2;
          }
          else if (cp < 0x10000)
          {
            utf8[0] = (char)(0xE0 | (cp >> 12));
            utf8[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
            utf8[2] = (char)(0x80 | (cp & 0x3F));
            n = 3;
          }
          else
          {
            utf8[0] = (char)(0xF0 | (cp >> 18));
            utf8[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
            utf8[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
            utf8[3] = (char)(0x80 | (cp & 0x3F));
            n = 4;
          }
          if (length + n > capacity)
          {
            capacity *= 2;
            char* nb = (char*)realloc(buffer, capacity);
            if (nb == NULL) { free(buffer); return NULL_VAL; }
            buffer = nb;
          }
          memcpy(buffer + length, utf8, n);
          length += n;
          continue;
        }
        default:
          free(buffer);
          jsonFail(p, "bad escape");
          return NULL_VAL;
      }
      c = (unsigned char)c;
    }
    else if (c < 0x20)
    {
      // Control characters must be escaped in JSON.
      free(buffer);
      jsonFail(p, "unescaped control character");
      return NULL_VAL;
    }
    else
    {
      p->cur++;
    }

    if (length + 1 > capacity)
    {
      capacity *= 2;
      char* nb = (char*)realloc(buffer, capacity);
      if (nb == NULL) { free(buffer); return NULL_VAL; }
      buffer = nb;
    }
    buffer[length++] = (char)c;
  }

  free(buffer);
  jsonFail(p, "unterminated string");
  return NULL_VAL;
}

static Value parseNumber(JsonParser* p)
{
  const char* start = p->cur;
  if (p->cur < p->end && *p->cur == '-') p->cur++;

  // Integer part: 0 or [1-9][0-9]*
  if (p->cur >= p->end || !isdigit((unsigned char)*p->cur))
  {
    jsonFail(p, "invalid number");
    return NULL_VAL;
  }
  if (*p->cur == '0')
  {
    p->cur++;
  }
  else
  {
    while (p->cur < p->end && isdigit((unsigned char)*p->cur)) p->cur++;
  }

  // Fraction.
  if (p->cur < p->end && *p->cur == '.')
  {
    p->cur++;
    if (p->cur >= p->end || !isdigit((unsigned char)*p->cur))
    {
      jsonFail(p, "invalid number");
      return NULL_VAL;
    }
    while (p->cur < p->end && isdigit((unsigned char)*p->cur)) p->cur++;
  }

  // Exponent.
  if (p->cur < p->end && (*p->cur == 'e' || *p->cur == 'E'))
  {
    p->cur++;
    if (p->cur < p->end && (*p->cur == '+' || *p->cur == '-')) p->cur++;
    if (p->cur >= p->end || !isdigit((unsigned char)*p->cur))
    {
      jsonFail(p, "invalid number");
      return NULL_VAL;
    }
    while (p->cur < p->end && isdigit((unsigned char)*p->cur)) p->cur++;
  }

  // Copy to a NUL-terminated buffer for strtod.
  size_t len = (size_t)(p->cur - start);
  char* buf = (char*)malloc(len + 1);
  if (buf == NULL) return NULL_VAL;
  memcpy(buf, start, len);
  buf[len] = '\0';
  double d = strtod(buf, NULL);
  free(buf);

  return NUM_VAL(d);
}

static Value parseArray(JsonParser* p)
{
  // p->cur is past '['.
  if (++p->depth > JSON_MAX_DEPTH)
  {
    jsonFail(p, "nesting too deep");
    return NULL_VAL;
  }

  ObjList* list = liodasNewList(p->vm, 0);
  liodasPushRoot(p->vm, (Obj*)list);

  skipWs(p);
  if (consume(p, ']'))
  {
    p->depth--;
    liodasPopRoot(p->vm);
    return OBJ_VAL(list);
  }

  for (;;)
  {
    Value element = parseValue(p);
    if (p->failed)
    {
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }
    liodasValueBufferWrite(p->vm, &list->elements, element);

    if (consume(p, ']')) break;
    if (!consume(p, ','))
    {
      jsonFail(p, "expected ',' or ']'");
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }
  }

  p->depth--;
  liodasPopRoot(p->vm);
  return OBJ_VAL(list);
}

static Value parseObject(JsonParser* p)
{
  // p->cur is past '{'.
  if (++p->depth > JSON_MAX_DEPTH)
  {
    jsonFail(p, "nesting too deep");
    return NULL_VAL;
  }

  ObjMap* map = liodasNewMap(p->vm);
  liodasPushRoot(p->vm, (Obj*)map);

  skipWs(p);
  if (consume(p, '}'))
  {
    p->depth--;
    liodasPopRoot(p->vm);
    return OBJ_VAL(map);
  }

  for (;;)
  {
    skipWs(p);
    if (p->cur >= p->end || *p->cur != '"')
    {
      jsonFail(p, "expected object key");
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }

    Value key = parseString(p);
    if (p->failed)
    {
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }

    if (!consume(p, ':'))
    {
      jsonFail(p, "expected ':'");
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }

    Value val = parseValue(p);
    if (p->failed)
    {
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }

    liodasMapSet(p->vm, map, key, val);

    if (consume(p, '}')) break;
    if (!consume(p, ','))
    {
      jsonFail(p, "expected ',' or '}'");
      liodasPopRoot(p->vm);
      return NULL_VAL;
    }
  }

  p->depth--;
  liodasPopRoot(p->vm);
  return OBJ_VAL(map);
}

static Value parseValue(JsonParser* p)
{
  skipWs(p);
  if (p->cur >= p->end)
  {
    jsonFail(p, "unexpected end of input");
    return NULL_VAL;
  }

  char c = *p->cur;
  switch (c)
  {
    case '{': p->cur++; return parseObject(p);
    case '[': p->cur++; return parseArray(p);
    case '"': return parseString(p);
    case 't':
      if (p->end - p->cur >= 4 && memcmp(p->cur, "true", 4) == 0)
      {
        p->cur += 4;
        return TRUE_VAL;
      }
      break;
    case 'f':
      if (p->end - p->cur >= 5 && memcmp(p->cur, "false", 5) == 0)
      {
        p->cur += 5;
        return FALSE_VAL;
      }
      break;
    case 'n':
      if (p->end - p->cur >= 4 && memcmp(p->cur, "null", 4) == 0)
      {
        p->cur += 4;
        return NULL_VAL;
      }
      break;
    default:
      if (c == '-' || isdigit((unsigned char)c)) return parseNumber(p);
      break;
  }

  jsonFail(p, "unexpected character");
  return NULL_VAL;
}

void jsonParse(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);

  if (!IS_STRING(vm->apiStack[1]))
  {
    liodasSetSlotString(vm, 0, "Argument must be a string.");
    liodasAbortFiber(vm, 0);
    return;
  }

  int length = 0;
  const char* text = liodasGetSlotBytes(vm, 1, &length);

  JsonParser p;
  p.vm = vm;
  p.start = text;
  p.cur = text;
  p.end = text + length;
  p.depth = 0;
  p.failed = false;

  Value result = parseValue(&p);
  if (!p.failed)
  {
    skipWs(&p);
    if (p.cur != p.end)
    {
      jsonFail(&p, "trailing characters");
    }
  }

  if (p.failed)
  {
    // fiber->error is already set; returning lets the VM raise it.
    return;
  }

  // Move the result into slot 0 via the API: easiest is to stash it as a
  // list? No — write it directly. The C API can't set arbitrary Values, so
  // use the internal stack: place result where slot 0 expects.
  vm->apiStack[0] = result;
}

// --- Serializer ---

typedef struct
{
  LiodasVM* vm;
  char* data;
  size_t length;
  size_t capacity;
  int depth;
  bool failed;
} JsonWriter;

static void writeRaw(JsonWriter* w, const char* text, size_t len)
{
  if (w->length + len > w->capacity)
  {
    size_t nc = w->capacity < 256 ? 256 : w->capacity * 2;
    while (nc < w->length + len) nc *= 2;
    char* nb = (char*)realloc(w->data, nc);
    if (nb == NULL) { w->failed = true; return; }
    w->data = nb;
    w->capacity = nc;
  }
  memcpy(w->data + w->length, text, len);
  w->length += len;
}

static void writeChar(JsonWriter* w, char c)
{
  writeRaw(w, &c, 1);
}

static void writeEscapedString(JsonWriter* w, const char* s, size_t len)
{
  writeChar(w, '"');
  for (size_t i = 0; i < len; i++)
  {
    unsigned char c = (unsigned char)s[i];
    switch (c)
    {
      case '"':  writeRaw(w, "\\\"", 2); break;
      case '\\': writeRaw(w, "\\\\", 2); break;
      case '\b': writeRaw(w, "\\b", 2); break;
      case '\f': writeRaw(w, "\\f", 2); break;
      case '\n': writeRaw(w, "\\n", 2); break;
      case '\r': writeRaw(w, "\\r", 2); break;
      case '\t': writeRaw(w, "\\t", 2); break;
      default:
        if (c < 0x20)
        {
          char esc[7];
          snprintf(esc, sizeof(esc), "\\u%04x", c);
          writeRaw(w, esc, 6);
        }
        else
        {
          writeChar(w, (char)c);
        }
    }
  }
  writeChar(w, '"');
}

static void writeValue(JsonWriter* w, Value v);

static void writeIndent(JsonWriter* w)
{
  for (int i = 0; i < w->depth; i++) writeRaw(w, "  ", 2);
}

static void writeList(JsonWriter* w, ObjList* list)
{
  writeChar(w, '[');
  if (list->elements.count > 0)
  {
    w->depth++;
    for (uint32_t i = 0; i < list->elements.count; i++)
    {
      if (i > 0) writeChar(w, ',');
      writeChar(w, '\n');
      writeIndent(w);
      writeValue(w, list->elements.data[i]);
      if (w->failed) return;
    }
    w->depth--;
    writeChar(w, '\n');
    writeIndent(w);
  }
  writeChar(w, ']');
}

static void writeMap(JsonWriter* w, ObjMap* map)
{
  writeChar(w, '{');
  bool first = true;
  w->depth++;
  for (uint32_t i = 0; i < map->capacity; i++)
  {
    MapEntry* entry = &map->entries[i];
    if (IS_UNDEFINED(entry->key)) continue;

    if (!first) writeChar(w, ',');
    first = false;
    writeChar(w, '\n');
    writeIndent(w);

    if (!IS_STRING(entry->key))
    {
      w->failed = true;
      w->vm->fiber->error = CONST_STRING(w->vm,
          "JSON object keys must be strings.");
      return;
    }
    ObjString* key = AS_STRING(entry->key);
    writeEscapedString(w, key->value, key->length);
    writeRaw(w, ": ", 2);
    writeValue(w, entry->value);
    if (w->failed) return;
  }
  w->depth--;
  if (!first)
  {
    writeChar(w, '\n');
    writeIndent(w);
  }
  writeChar(w, '}');
}

static void writeValue(JsonWriter* w, Value v)
{
  if (++w->depth > JSON_MAX_DEPTH)
  {
    w->failed = true;
    w->vm->fiber->error = CONST_STRING(w->vm, "JSON nesting too deep.");
    return;
  }
  w->depth--;

  if (IS_NULL(v))            { writeRaw(w, "null", 4);  return; }
  if (v == TRUE_VAL)         { writeRaw(w, "true", 4);  return; }
  if (v == FALSE_VAL)        { writeRaw(w, "false", 5); return; }

  if (IS_NUM(v))
  {
    double d = AS_NUM(v);
    if (!isfinite(d))
    {
      // NaN/Infinity have no JSON representation.
      writeRaw(w, "null", 4);
      return;
    }
    Value s = liodasNumToString(w->vm, d);
    ObjString* str = AS_STRING(s);
    writeRaw(w, str->value, str->length);
    return;
  }

  if (IS_STRING(v))
  {
    ObjString* s = AS_STRING(v);
    writeEscapedString(w, s->value, s->length);
    return;
  }

  if (IS_LIST(v)) { writeList(w, AS_LIST(v)); return; }
  if (IS_MAP(v))  { writeMap(w, AS_MAP(v));  return; }

  w->failed = true;
  w->vm->fiber->error = liodasStringFormat(w->vm,
      "Cannot serialize @ to JSON.", v);
}

void jsonStringify(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);

  JsonWriter w;
  w.vm = vm;
  w.data = NULL;
  w.length = 0;
  w.capacity = 0;
  w.depth = 0;
  w.failed = false;

  writeValue(&w, vm->apiStack[1]);

  if (w.failed || w.data == NULL)
  {
    free(w.data);
    if (!liodasHasError(vm->fiber))
    {
      vm->fiber->error = CONST_STRING(vm, "JSON serialization failed.");
    }
    return;
  }

  Value result = liodasNewStringLength(vm, w.data, w.length);
  free(w.data);
  vm->apiStack[0] = result;
}
