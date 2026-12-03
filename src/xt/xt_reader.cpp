// Parasolid XT reader. See xt_reader.h.
#include "xt_reader.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace xt {

static const double kNaN = std::numeric_limits<double>::quiet_NaN();

#include "xt_schema_data.inc"

void NodeDef::index() {
  byName.clear();
  variable = false;
  for (size_t i = 0; i < fields.size(); ++i) {
    byName[fields[i].name] = (int)i;
    if (fields[i].nElts == 1) variable = true;
  }
}

// ---------------------------------------------------------------- Node access
int Node::field(const char* name) const {
  if (!def) return -1;
  auto it = def->byName.find(name);
  return it == def->byName.end() ? -1 : it->second;
}
double Node::num(const char* name, int k) const {
  int f = field(name);
  if (f < 0 || off[f] + k >= off[f + 1]) return kNaN;
  return vals[off[f] + k];
}
int Node::ptr(const char* name, int k) const {
  double v = num(name, k);
  return std::isnan(v) ? 0 : (int)v;
}
char Node::chr(const char* name) const {
  double v = num(name, 0);
  return std::isnan(v) ? 0 : (char)(int)v;
}
int Node::count(const char* name) const {
  int f = field(name);
  return f < 0 ? 0 : off[f + 1] - off[f];
}
bool Node::vec(const char* name, double out[3]) const {
  int f = field(name);
  if (f < 0 || off[f + 1] - off[f] < 3) return false;
  for (int i = 0; i < 3; ++i) {
    out[i] = vals[off[f] + i];
    if (std::isnan(out[i])) return false;
  }
  return true;
}

// ---------------------------------------------------------------- schemas
static bool effective(const FieldDef& f) { return f.xmt || f.nElts == 1; }

// One built-in table entry: "<type> <NAME>|<name>:<t>[n|][!],...".
static NodeDef decodeDef(const char* s) {
  NodeDef d;
  const char* bar = std::strchr(s, '|');
  std::string head(s, bar ? (size_t)(bar - s) : std::strlen(s));
  d.type = std::atoi(head.c_str());
  size_t sp = head.find(' ');
  d.name = sp == std::string::npos ? std::string() : head.substr(sp + 1);
  if (bar) {
    std::stringstream ss(bar + 1);
    std::string item;
    while (std::getline(ss, item, ',')) {
      FieldDef f;
      size_t c = item.find(':');
      f.name = item.substr(0, c);
      f.type = item[c + 1];
      f.ptrClass = f.type == 'p' ? 1 : 0;
      size_t br = item.find('[', c);
      if (br != std::string::npos) f.nElts = item[br + 1] == ']' ? 1 : std::atoi(item.c_str() + br + 1);
      f.xmt = item.back() != '!';
      d.fields.push_back(f);
    }
  }
  d.index();
  return d;
}

void Schema::builtin(int version) {
  nodes.clear();
  for (unsigned short i : kBaseDefs) {
    NodeDef d = decodeDef(kNodeDefs[i]);
    nodes[d.type] = d;
  }
  if (version == kBaseVersion) return;
  // Nearest known version at or below the requested one (or the oldest one).
  const VersionPatch* best = nullptr;
  for (const auto& p : kPatches) {
    if (p.version <= version && (!best || p.version > best->version)) best = &p;
  }
  if (!best && version < kBaseVersion) best = &kPatches[0];
  if (!best || (version > kBaseVersion && best->version < kBaseVersion)) return;  // base is nearest
  for (int i = 0; i < best->count; ++i) {
    NodeDef d = decodeDef(kNodeDefs[best->defs[i]]);
    nodes[d.type] = d;
  }
}

static std::vector<std::string> splitSemi(const std::string& line) {
  std::vector<std::string> parts;
  size_t s = 0;
  for (;;) {
    size_t e = line.find(';', s);
    std::string part = line.substr(s, e == std::string::npos ? std::string::npos : e - s);
    while (!part.empty() && part.front() == ' ') part.erase(part.begin());
    while (!part.empty() && (part.back() == ' ' || part.back() == '\r')) part.pop_back();
    parts.push_back(part);
    if (e == std::string::npos) break;
    s = e + 1;
  }
  return parts;
}

bool Schema::load(const std::string& path, std::string& err) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) { err = "cannot open schema " + path; return false; }
  std::string line;
  bool body = false;
  NodeDef* cur = nullptr;
  while (std::getline(f, line)) {
    if (!body) {
      if (line.rfind("**END_OF_HEADER", 0) == 0) body = true;
      continue;
    }
    auto parts = splitSemi(line);
    if (parts.size() < 3) continue;
    int a = 0, b = 0, c = 0;
    if (std::sscanf(parts[2].c_str(), "%d %d %d", &a, &b, &c) != 3) continue;
    const std::string& head = parts[0];
    if (!head.empty() && std::isdigit((unsigned char)head[0])) {
      // "<type> <NAME>; <description>; <xmt> <nfields> <variable>"
      int type = std::atoi(head.c_str());
      size_t sp = head.find(' ');
      if (cur) cur->index();
      cur = &nodes[type];
      cur->type = type;
      cur->name = sp == std::string::npos ? head : head.substr(sp + 1);
      cur->fields.clear();
    } else if (cur && parts[1].size() == 1) {
      // "<name>; <type>; <xmt> <class> <n_elts>"
      FieldDef fd;
      fd.name = head;
      fd.type = parts[1][0];
      fd.xmt = a != 0;
      fd.ptrClass = b;
      fd.nElts = c;
      if (effective(fd)) cur->fields.push_back(fd);
    }
  }
  if (cur) cur->index();
  if (nodes.empty()) { err = "empty schema " + path; return false; }
  return true;
}

std::vector<std::string> schemaDirs(const std::string& exeDir) {
  std::vector<std::string> dirs;
  if (const char* env = std::getenv("XT_SCHEMA_DIR")) {
    std::stringstream ss(env);
    std::string d;
    while (std::getline(ss, d, ';')) if (!d.empty()) dirs.push_back(d);
  }
  if (!exeDir.empty()) dirs.push_back((fs::u8path(exeDir) / "schema").u8string());
  return dirs;
}

// Schema for a version: a schema file from an override folder, else the built-in table.
static void loadSchema(int number, const std::vector<std::string>& dirs, Schema& s) {
  std::error_code ec;
  for (const auto& d : dirs)
    for (const char* prefix : {"sch_", "SCH_", "Sch_"}) {
      fs::path p = fs::u8path(d) / (std::string(prefix) + std::to_string(number) + ".s_t");
      std::string err;
      if (fs::exists(p, ec) && s.load(p.u8string(), err)) return;
    }
  s.builtin(number);
}

// ---------------------------------------------------------------- input streams
bool looksLikeXt(const std::string& d) {
  const size_t n = std::min<size_t>(d.size(), 4096);
  std::string head = d.substr(0, n);
  return head.find("**PARASOLID") != std::string::npos ||
         (head.find("**ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos &&
          head.find("**END_OF_HEADER") != std::string::npos) ||
         head.rfind("T51 : TRANSMIT FILE", 0) == 0 ||
         (head.size() > 12 && std::memcmp(head.data(), "PS\0\0", 4) == 0 && head.find("TRANSMIT FILE") == 8);
}

namespace {

// Node types visible at the PK interface: these carry user fields when USFLD_SIZE > 0.
bool pkVisible(int t) {
  switch (t) {
    case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 19:
    case 29: case 30: case 31: case 32: case 38:
    case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 60: case 67: case 68:
    case 80: case 81: case 90: case 100: case 120: case 124: case 130: case 133: case 134: case 137:
      return true;
  }
  return false;
}

int typeWidth(char t) {
  switch (t) {
    case 'i': return 2;
    case 'v': case 'h': return 3;
    case 'b': return 6;
  }
  return 1;
}

// The two encodings differ only in how primitive items are written; the node structure
// is the same. Text: numbers as decimal text followed by a space, chars and logicals as
// single characters, nulls as '?'. Binary: typed big-endian values ("neutral" binary).
class In {
 public:
  explicit In(std::string s) : s_(std::move(s)) {}
  virtual ~In() = default;
  [[noreturn]] void fail(const std::string& what) const {
    throw std::runtime_error(what + " at offset " + std::to_string(p_));
  }
  virtual int nodeType() = 0;
  virtual int varLength() = 0;
  virtual int index() = 0;
  virtual double scalar(char type) = 0;   // one value of a field type (u c l n w d p f)
  virtual bool nullVector() = 0;          // text '?' standing for a whole null vector
  virtual std::string shortString() = 0;  // embedded-schema strings
  virtual int byteValue() = 0;            // embedded-schema byte (field counts, 255 flag)
  virtual int shortValue() = 0;           // embedded-schema short (pointer class)
  virtual int positive() = 0;             // embedded-schema positive integer (n_elts)
  virtual bool logical() = 0;
  virtual char character() = 0;
  virtual std::string chars(int n) = 0;   // variable-length character field
  virtual int userField() = 0;

 protected:
  unsigned char byte() {
    if (p_ >= s_.size()) fail("unexpected end of data");
    return (unsigned char)s_[p_++];
  }
  std::string s_;
  size_t p_ = 0;
};

class TextIn : public In {
 public:
  using In::In;
  int nodeType() override { return (int)readInt(); }
  int varLength() override { return (int)readInt(); }
  int index() override { return (int)readInt(); }
  double scalar(char t) override {
    switch (t) {
      case 'c': return (unsigned char)byte();
      case 'l': return logical() ? 1.0 : 0.0;
      case 'f': return readDouble();
      default: {  // u n w d p
        if (peek() == '?') { ++p_; return kNaN; }
        return (double)readInt();
      }
    }
  }
  bool nullVector() override {
    if (peek() != '?') return false;
    ++p_;
    return true;
  }
  std::string shortString() override {
    long long n = readInt();
    if (n < 0 || n > 100000) fail("bad string length");
    return chars((int)n);
  }
  int byteValue() override { return (int)readInt(); }
  int shortValue() override { return (int)readInt(); }
  int positive() override { return (int)readInt(); }
  bool logical() override {
    char c = peek();
    if (c == 'T' || c == 'F') { ++p_; return c == 'T'; }
    return readInt() != 0;
  }
  char character() override { return (char)byte(); }
  // Characters with the V12.1+ / V14 text escapes.
  std::string chars(int n) override {
    std::string out;
    while ((int)out.size() < n) {
      char c = (char)byte();
      if (c == '\\') {
        char e = (char)byte();
        switch (e) {
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case '0': out += '\0'; break;
          case '9': out.append(9, ' '); break;
          default: out += e; break;
        }
      } else {
        out += c;
      }
    }
    return out;
  }
  int userField() override { return (int)readInt(); }

  long long readInt() {
    while (p_ < s_.size() && s_[p_] == ' ') ++p_;  // tolerate extra blanks
    const char* b = s_.c_str() + p_;
    char* e = nullptr;
    long long v = std::strtoll(b, &e, 10);
    if (e == b) fail("integer expected");
    p_ += (size_t)(e - b);
    if (p_ < s_.size() && s_[p_] == ' ') ++p_;
    return v;
  }

 private:
  char peek() const { return p_ < s_.size() ? s_[p_] : '\0'; }
  double readDouble() {
    while (p_ < s_.size() && s_[p_] == ' ') ++p_;
    if (peek() == '?') { ++p_; return kNaN; }
    const char* b = s_.c_str() + p_;
    char* e = nullptr;
    double v = std::strtod(b, &e);
    if (e == b) fail("number expected");
    p_ += (size_t)(e - b);
    if (p_ < s_.size() && s_[p_] == ' ') ++p_;
    return v;
  }
};

class BinaryIn : public In {
 public:
  BinaryIn(std::string s, bool bigEndian) : In(std::move(s)), be_(bigEndian) {}
  int nodeType() override { return i16(); }
  int varLength() override { return i32(); }
  int index() override { return pointer(); }
  double scalar(char t) override {
    switch (t) {
      case 'c': case 'u': case 'l': return byte();
      case 'n': case 'w': { int v = i16(); return v == -32764 ? kNaN : v; }
      case 'd': { int v = i32(); return v == -32764 ? kNaN : v; }
      case 'p': return pointer();
      case 'f': {
        double v = f64();
        return std::fabs(v + 3.14158e13) < 1e7 ? kNaN : v;  // Parasolid's null real
      }
    }
    fail(std::string("unknown field type ") + t);
  }
  bool nullVector() override { return false; }
  std::string shortString() override { return chars(byte()); }
  int byteValue() override { return byte(); }
  int shortValue() override { return i16(); }
  int positive() override { return pointer(); }
  bool logical() override { return byte() != 0; }
  char character() override { return (char)byte(); }
  std::string chars(int n) override {
    if (n < 0 || p_ + (size_t)n > s_.size()) fail("bad string length");
    std::string out = s_.substr(p_, (size_t)n);
    p_ += (size_t)n;
    return out;
  }
  int userField() override { return i32(); }

  int i16() {
    uint16_t a = byte(), b = byte();
    return (int16_t)(be_ ? (a << 8 | b) : (b << 8 | a));
  }
  int i32() {
    uint32_t v = 0;
    unsigned char b[4];
    for (auto& x : b) x = byte();
    for (int i = 0; i < 4; ++i) v = v << 8 | b[be_ ? i : 3 - i];
    return (int32_t)v;
  }

 private:
  // Indices < 32767 are one short (index + 1); larger ones a negative remainder and a quotient.
  int pointer() {
    int r = i16(), q = 0;
    if (r < 0) { q = i16(); r = -r; }
    return q * 32767 + r - 1;
  }
  double f64() {
    unsigned char b[8];
    for (auto& x : b) x = byte();
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = v << 8 | b[be_ ? i : 7 - i];
    double d;
    std::memcpy(&d, &v, 8);
    return d;
  }
  bool be_;
};

// Data after the text header. Text files: line breaks removed (they are not significant).
std::string afterHeader(const std::string& d) {
  size_t h = d.find("**END_OF_HEADER");
  if (h == std::string::npos) return d;
  size_t nl = d.find('\n', h);
  return nl == std::string::npos ? std::string() : d.substr(nl + 1);
}

std::string joinLines(const std::string& d) {
  std::string out;
  out.reserve(d.size());
  size_t i = 0;
  while (i < d.size()) {
    size_t nl = d.find('\n', i);
    size_t e = nl == std::string::npos ? d.size() : nl;
    size_t le = e;
    while (le > i && (d[le - 1] == '\r' || d[le - 1] == ' ')) --le;
    out.append(d, i, le - i);
    if (nl == std::string::npos) break;
    i = nl + 1;
  }
  return out;
}

FieldDef readFieldSpec(In& in) {
  FieldDef f;
  f.name = in.shortString();
  f.ptrClass = in.shortValue();
  f.nElts = in.positive();
  if (f.ptrClass != 0) f.type = 'p';
  else {
    std::string t = in.shortString();
    if (t.size() != 1) in.fail("bad field type '" + t + "'");
    f.type = t[0];
  }
  f.xmt = f.nElts == 1 ? in.logical() : true;
  return f;
}

}  // namespace

bool read(const std::string& data, const std::vector<std::string>& dirs, File& out, std::string& err) {
  try {
    std::string body = afterHeader(data);
    std::unique_ptr<In> owner;
    if (body.size() >= 4 && std::memcmp(body.data(), "PS\0\0", 4) == 0) {
      out.binary = true;
      auto b = std::make_unique<BinaryIn>(body.substr(4), true);
      out.modeller = b->chars(b->i16());
      out.schemaName = b->chars(b->i32());
      owner = std::move(b);
    } else {
      size_t s = body.find_first_not_of(" \r\n");
      if (s == std::string::npos || body[s] != 'T') throw std::runtime_error("unknown transmit format");
      auto t = std::make_unique<TextIn>(joinLines(body.substr(s + 1)));
      out.modeller = t->shortString();
      out.schemaName = t->shortString();
      owner = std::move(t);
    }
    In& in = *owner;

    // SCH_<modeller>_<schema>[_<base schema>]
    std::vector<int> parts;
    {
      std::stringstream ss(out.schemaName);
      std::string tok;
      while (std::getline(ss, tok, '_'))
        if (!tok.empty() && std::isdigit((unsigned char)tok[0])) parts.push_back(std::atoi(tok.c_str()));
    }
    if (parts.size() < 2) in.fail("unexpected schema name " + out.schemaName);
    out.schemaVersion = parts[1];
    const bool embedded = parts.size() >= 3;
    if (embedded) {
      out.baseSchema = parts[2];
      in.shortValue();  // maximum number of node types
    }
    out.userFieldSize = out.binary ? static_cast<BinaryIn&>(in).i32() : (int)static_cast<TextIn&>(in).readInt();
    if (out.userFieldSize < 0 || out.userFieldSize > 64) in.fail("bad user field size");

    out.schema = std::make_shared<Schema>();
    Schema& schema = *out.schema;
    loadSchema(embedded ? out.baseSchema : out.schemaVersion, dirs, schema);

    std::unordered_map<int, const NodeDef*> defs;  // definitions in effect for this file
    for (;;) {
      int type = in.nodeType();
      if (type == 1) {
        int idx = in.index();
        if (idx == 0) break;  // terminator
        in.fail("unexpected null node");
      }
      const NodeDef* def = nullptr;
      auto known = defs.find(type);
      if (known != defs.end()) def = known->second;
      else {
        const NodeDef* base = schema.find(type);
        if (embedded) {
          // First node of a type: the schema difference from the base follows.
          auto nd = std::make_unique<NodeDef>();
          nd->type = type;
          if (!base) {
            int n = in.byteValue();
            nd->name = in.shortString();
            in.shortString();  // description
            for (int i = 0; i < n; ++i) nd->fields.push_back(readFieldSpec(in));
          } else {
            nd->name = base->name;
            int n = in.byteValue();
            if (n == 255) nd->fields = base->fields;
            else {
              size_t bi = 0;
              for (;;) {
                char c = in.character();
                if (c == 'Z') break;
                if (c == 'C') {
                  if (bi >= base->fields.size()) in.fail("schema copy past end");
                  nd->fields.push_back(base->fields[bi++]);
                } else if (c == 'D') ++bi;
                else if (c == 'I' || c == 'A') nd->fields.push_back(readFieldSpec(in));
                else in.fail(std::string("bad schema edit '") + c + "'");
              }
              if ((int)nd->fields.size() != n) in.fail("schema delta field count mismatch");
            }
          }
          nd->index();
          def = nd.get();
          out.ownDefs.push_back(std::move(nd));
        } else {
          if (!base) in.fail("node type " + std::to_string(type) + " not in schema");
          def = base;
        }
        defs[type] = def;
      }

      Node node;
      node.type = type;
      node.def = def;
      if (def->variable) node.varlen = in.varLength();
      node.index = in.index();
      node.off.reserve(def->fields.size() + 1);
      for (const auto& f : def->fields) {
        node.off.push_back((int)node.vals.size());
        if (!f.xmt) continue;
        int cnt = f.nElts == 0 ? 1 : (f.nElts == 1 ? node.varlen : f.nElts);
        if (cnt < 0 || cnt > 50000000) in.fail("bad field length");
        if (f.nElts == 1 && f.type == 'c') { node.text = in.chars(cnt); continue; }
        const int w = typeWidth(f.type);
        for (int k = 0; k < cnt; ++k) {
          if (w > 1) {  // interval, vector, box: doubles, a text '?' nulls them all
            if (in.nullVector()) for (int j = 0; j < w; ++j) node.vals.push_back(kNaN);
            else for (int j = 0; j < w; ++j) node.vals.push_back(in.scalar('f'));
          } else {
            node.vals.push_back(in.scalar(f.type));
          }
        }
      }
      node.off.push_back((int)node.vals.size());
      if (out.userFieldSize > 0 && pkVisible(type))
        for (int i = 0; i < out.userFieldSize; ++i) in.userField();
      out.order.push_back(node.index);
      out.nodes[node.index] = std::move(node);
    }
    return true;
  } catch (const std::exception& e) {
    err = e.what();
    return false;
  }
}

}  // namespace xt
