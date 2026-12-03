// Parasolid XT reader: schema-driven parser for transmit files (.x_t text, .x_b binary).
//
// The XT format is documented publicly by Siemens ("Parasolid XT Format Reference").
// Node layouts come from a built-in table of format facts (xt_schema_data.inc: field
// names, types and counts for each schema version), plus the schema delta embedded in
// V14+ files. No Parasolid code or schema files are needed at run time; a folder with
// schema files can still be given in XT_SCHEMA_DIR to override the table.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace xt {

struct FieldDef {
  std::string name;
  char type = 'd';   // u c l n w d p f i v b h
  int ptrClass = 0;  // non-zero for pointer fields
  int nElts = 0;     // 0 scalar, 1 variable length, n>1 fixed array
  bool xmt = true;   // written to transmit files
};

struct NodeDef {
  int type = 0;
  std::string name;
  bool variable = false;
  std::vector<FieldDef> fields;  // "effective" fields (xmt or variable), in file order
  std::unordered_map<std::string, int> byName;
  void index();
};

struct Schema {
  std::map<int, NodeDef> nodes;
  bool load(const std::string& path, std::string& err);  // Parasolid schema file (sch_*.s_t)
  void builtin(int version);                               // built-in table, nearest version
  const NodeDef* find(int type) const {
    auto it = nodes.find(type);
    return it == nodes.end() ? nullptr : &it->second;
  }
};

struct Node {
  int type = 0, index = 0, varlen = 0;
  const NodeDef* def = nullptr;
  std::vector<double> vals;  // all values flattened; nulls are NaN, chars are their code
  std::vector<int> off;      // field i occupies vals[off[i] .. off[i+1])
  std::string text;          // variable-length character data (e.g. attribute names)

  int field(const char* name) const;
  bool has(const char* name) const { return field(name) >= 0; }
  double num(const char* name, int k = 0) const;  // NaN when null or missing
  int ptr(const char* name, int k = 0) const;      // 0 when null or missing
  char chr(const char* name) const;                // 0 when missing
  int count(const char* name) const;
  bool vec(const char* name, double out[3]) const;  // false when null or missing
};

struct File {
  std::string modeller, schemaName;
  bool binary = false;
  int schemaVersion = 0, baseSchema = 0, userFieldSize = 0;
  std::unordered_map<int, Node> nodes;
  std::vector<int> order;                          // node indices in file order
  std::shared_ptr<Schema> schema;                  // owns the definitions nodes point to
  std::vector<std::unique_ptr<NodeDef>> ownDefs;   // defs created from embedded schema
  const Node* get(int index) const {
    if (index <= 0) return nullptr;
    auto it = nodes.find(index);
    return it == nodes.end() ? nullptr : &it->second;
  }
};

// True when the data looks like a Parasolid transmit file (text or binary).
bool looksLikeXt(const std::string& data);

// Folders with schema files that override the built-in table (XT_SCHEMA_DIR, <exeDir>\schema).
std::vector<std::string> schemaDirs(const std::string& exeDir);

// Parses a transmit file. On failure returns false and sets err.
bool read(const std::string& data, const std::vector<std::string>& dirs, File& out, std::string& err);

}  // namespace xt
