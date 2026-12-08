// Mata Script ('.matasc', the script language of mata's CLI; see
// docs/src/script-language.md of mata) on the library of an interpreter: the
// portable subset that every interpreter can run, described in README.md.
//
// A script is checked as a whole before any input is loaded: a form outside
// the subset, an operation the library lacks, an unknown name or a parameter
// without a value is an Error, '<line>:<column>: <message>'. Then the declared
// inputs are loaded by the library's loader, whose records are printed, and
// the forms run in order. Every library call runs with std::cout silenced, so
// that only the script's records reach the output.
#ifndef MATASC_H
#define MATASC_H

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "../utils/bench.hh"

namespace matasc {

/// An error at a place of the script.
class Error : public std::runtime_error {
public:
  Error(std::size_t line, std::size_t column, const std::string &message)
      : std::runtime_error(std::to_string(line) + ":" + std::to_string(column) +
                           ": " + message) {}
};

/// A form or an expression: an atom or a parenthesised list.
struct Node {
  enum class Kind { List, Name, Keyword, Input, Integer, String, Bool, None };
  Kind kind{Kind::List};
  std::string text{}; // of a Name, Keyword, Input or String
  std::int64_t integer{};
  bool boolean{};
  std::size_t line{};
  std::size_t column{};
  std::vector<Node> items{};

  [[noreturn]] void fail(const std::string &message) const {
    throw Error(line, column, message);
  }

  bool is(Kind of) const { return kind == of; }

  /// The name an application starts with, or "".
  std::string_view head() const {
    return kind == Kind::List && !items.empty() && items[0].is(Kind::Name)
               ? std::string_view{items[0].text}
               : std::string_view{};
  }
};

namespace detail {

inline bool is_name_char(char c) {
  const auto byte{static_cast<unsigned char>(c)};
  return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
         (byte >= '0' && byte <= '9') || byte >= 0x80 ||
         std::string_view{"-_?!*+/<=>.:"}.find(c) != std::string_view::npos;
}

/// Reads the forms of a script: ';' comments, a '#!' first line, strings in
/// which '""' is the only escape.
class Reader {
public:
  explicit Reader(std::string_view source) : source_(source) {
    if (source_.starts_with("#!")) {
      while (!at_end() && peek() != '\n') {
        bump();
      }
    }
  }

  std::vector<Node> forms() {
    std::vector<Node> result{};
    for (skip_layout(); !at_end(); skip_layout()) {
      result.push_back(node());
    }
    return result;
  }

private:
  std::string_view source_;
  std::size_t offset_{0};
  std::size_t line_{1};
  std::size_t column_{1};

  bool at_end() const { return offset_ == source_.size(); }
  char peek() const { return source_[offset_]; }

  char bump() {
    const char c{source_[offset_++]};
    if (c == '\n') {
      ++line_;
      column_ = 1;
    } else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
      ++column_; // a column per character, not per byte of UTF-8
    }
    return c;
  }

  void skip_layout() {
    while (!at_end()) {
      const char c{peek()};
      if (c == ';') {
        while (!at_end() && peek() != '\n') {
          bump();
        }
      } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                 c == '\f' || c == '\v') {
        bump();
      } else {
        return;
      }
    }
  }

  std::string take_name() {
    const std::size_t start{offset_};
    while (!at_end() && is_name_char(peek())) {
      bump();
    }
    return std::string{source_.substr(start, offset_ - start)};
  }

  Node node() {
    Node result{};
    result.line = line_;
    result.column = column_;
    const char c{peek()};
    if (c == '(') {
      bump();
      for (skip_layout(); at_end() || peek() != ')'; skip_layout()) {
        if (at_end()) {
          result.fail("unclosed '('");
        }
        result.items.push_back(node());
      }
      bump();
      return result;
    }
    if (c == ')') {
      result.fail("unexpected ')'");
    }
    if (c == '"') {
      bump();
      result.kind = Node::Kind::String;
      while (true) {
        if (at_end()) {
          result.fail("unterminated string");
        }
        const char next{bump()};
        if (next == '"') {
          if (at_end() || peek() != '"') {
            return result;
          }
          bump();
        }
        result.text.push_back(next);
      }
    }
    if (c == ':' || c == '$') {
      bump();
      result.kind = c == ':' ? Node::Kind::Keyword : Node::Kind::Input;
      result.text = take_name();
      if (result.text.empty()) {
        result.fail(c == ':' ? "expected a keyword name"
                             : "expected an input reference name");
      }
      return result;
    }
    if (c >= '0' && c <= '9') {
      const std::string word{take_name()};
      result.kind = Node::Kind::Integer;
      const auto [end, error] = std::from_chars(
          word.data(), word.data() + word.size(), result.integer);
      if (error != std::errc{} || end != word.data() + word.size()) {
        result.fail("invalid integer '" + word + "'");
      }
      return result;
    }
    if (is_name_char(c)) {
      result.text = take_name();
      if (result.text == "true" || result.text == "false") {
        result.kind = Node::Kind::Bool;
        result.boolean = result.text == "true";
      } else {
        result.kind =
            result.text == "none" ? Node::Kind::None : Node::Kind::Name;
      }
      return result;
    }
    result.fail(std::string{"unexpected character '"} + c + "'");
  }
};

/// Discards everything written to it.
class NullBuffer : public std::streambuf {
protected:
  int overflow(int c) override { return traits_type::not_eof(c); }
  std::streamsize xsputn(const char *, std::streamsize count) override {
    return count;
  }
};

/// Silences std::cout while it lives: a library's own records of a call.
class Silence {
public:
  Silence() : saved_(std::cout.rdbuf(&null_buffer())) {}
  ~Silence() { std::cout.rdbuf(saved_); }
  Silence(const Silence &) = delete;
  Silence &operator=(const Silence &) = delete;

private:
  std::streambuf *saved_;

  static NullBuffer &null_buffer() {
    static NullBuffer buffer{};
    return buffer;
  }
};

/// A level of quiet evaluation while it lives.
class Quiet {
public:
  explicit Quiet(std::size_t &depth) : depth_(depth) { ++depth_; }
  ~Quiet() { --depth_; }
  Quiet(const Quiet &) = delete;
  Quiet &operator=(const Quiet &) = delete;

private:
  std::size_t &depth_;
};

} // namespace detail

/// The library calls of an interpreter that the operations of a script map
/// to; an empty function is an operation the library does not have.
template <typename A> struct Library {
  /// The automata of the files, in order; with @c one_per_file, exactly one
  /// per file, else every section of every file.
  std::function<std::vector<A>(const std::vector<std::string> &files)> load;
  bool one_per_file{false};
  /// Whether the library's automata are transducers: the 'nft:' operations
  /// and the sort Nft.
  bool transducers{false};
  std::function<A(const A &, const A &)> intersection;
  std::function<A(const A &, const A &)> uni;
  std::function<A(const A &, const A &)> concat;
  std::function<A(const A &, const A &)> compose;
  std::function<A(const A &)> complement;
  std::function<A(const A &)> determinize;
  std::function<A(const A &)> minimize;
  std::function<A(const A &)> trim;
  std::function<A(const A &)> domain;
  std::function<A(const A &)> range;
  std::function<A(const A &)> invert;
  std::function<bool(const A &)> is_empty;
  std::function<bool(const A &, const A &)> is_included;
  std::function<A(const A &language, const A &transducer)> image;
  /// The states and transitions.
  std::function<std::pair<std::size_t, std::size_t>(const A &)> size;
};

enum class Op {
  Intersection,
  Union,
  Concatenate,
  Compose,
  Complement,
  Determinize,
  Minimize,
  Trim,
  Invert,
  Empty,
  Included,
  Equivalent,
  States,
  Transitions,
  Apply,
  ProjectTo,
  ProjectOut,
  ToNfa,
};

/// An operation of the subset, with its number of positional arguments;
/// a folded one takes that many or more.
struct Operation {
  std::string_view name;
  Op op;
  std::size_t arity;
  bool folded{false};
};

inline constexpr std::array operations{
    Operation{"nfa:intersection", Op::Intersection, 2, true},
    Operation{"nfa:union-nondeterministic", Op::Union, 2, true},
    Operation{"nfa:concatenate", Op::Concatenate, 2, true},
    Operation{"nfa:complement", Op::Complement, 1},
    Operation{"nfa:determinize", Op::Determinize, 1},
    Operation{"nfa:minimize", Op::Minimize, 1},
    Operation{"nfa:language-empty?", Op::Empty, 1},
    Operation{"nfa:included?", Op::Included, 2},
    Operation{"nfa:equivalent?", Op::Equivalent, 2},
    Operation{"nfa:trim", Op::Trim, 1},
    Operation{"nfa:number-of-states", Op::States, 1},
    Operation{"nfa:number-of-transitions", Op::Transitions, 1},
    Operation{"nft:compose", Op::Compose, 2, true},
    Operation{"nft:apply", Op::Apply, 2},
    Operation{"nft:project-to", Op::ProjectTo, 2},
    Operation{"nft:project-out", Op::ProjectOut, 2},
    Operation{"nft:invert-levels", Op::Invert, 1},
    Operation{"nft:trim", Op::Trim, 1},
    Operation{"nft:union-nondeterministic", Op::Union, 2, true},
    Operation{"nft:concatenate", Op::Concatenate, 2, true},
    Operation{"nft:language-empty?", Op::Empty, 1},
    Operation{"nft:number-of-states", Op::States, 1},
    Operation{"nft:number-of-transitions", Op::Transitions, 1},
    Operation{"nft:to-nfa", Op::ToNfa, 1},
};

inline const Operation *find_operation(std::string_view name) {
  for (const Operation &operation : operations) {
    if (operation.name == name) {
      return &operation;
    }
  }
  return nullptr;
}

template <typename A>
bool supports(const Library<A> &library, const Operation &operation) {
  if (operation.name.starts_with("nft:") && !library.transducers) {
    return false;
  }
  switch (operation.op) {
  case Op::Intersection:
    return static_cast<bool>(library.intersection);
  case Op::Union:
    return static_cast<bool>(library.uni);
  case Op::Concatenate:
    return static_cast<bool>(library.concat);
  case Op::Compose:
    return static_cast<bool>(library.compose);
  case Op::Complement:
    return static_cast<bool>(library.complement);
  case Op::Determinize:
    return static_cast<bool>(library.determinize);
  case Op::Minimize:
    return static_cast<bool>(library.minimize);
  case Op::Trim:
    return static_cast<bool>(library.trim);
  case Op::Invert:
    return static_cast<bool>(library.invert);
  case Op::Empty:
    return static_cast<bool>(library.is_empty);
  case Op::Included:
  case Op::Equivalent:
    return static_cast<bool>(library.is_included);
  case Op::States:
  case Op::Transitions:
    return static_cast<bool>(library.size);
  case Op::Apply:
    return static_cast<bool>(library.image);
  case Op::ProjectTo:
  case Op::ProjectOut:
    return library.domain && library.range;
  case Op::ToNfa:
    return true;
  }
  return false;
}

/// The positional arguments a function takes, from min to max.
struct Arity {
  std::size_t min;
  std::size_t max;
};

inline constexpr std::size_t any_number{std::numeric_limits<std::size_t>::max()};

/// The functions of the subset other than the operations: they take no
/// keywords and can be passed by name, as to list:reduce.
inline std::optional<Arity> core_arity(std::string_view name) {
  static const std::map<std::string_view, Arity> core{
      {"concat", {0, any_number}}, {"to-string", {1, 1}},
      {"not", {1, 1}},             {"=", {2, 2}},
      {"+", {2, 2}},               {"-", {2, 2}},
      {"<", {2, 2}},               {"list", {0, any_number}},
      {"list:reduce", {2, 2}},     {"list:nth", {2, 2}},
      {"list:length", {1, 1}},     {"list:take", {2, 2}},
      {"list:drop", {2, 2}},       {"check", {1, 2}},
      {"assert", {1, 1}},          {"echo", {1, 1}},
  };
  const auto it{core.find(name)};
  return it == core.end() ? std::nullopt : std::optional{it->second};
}

/// Names of the language that a script cannot bind; those outside the subset
/// are rejected where they are used.
inline bool reserved(std::string_view name) {
  static const std::set<std::string_view> names{
      "let",        "->",          "time",           "define",
      "declare-input", "declare-inputs", "declare-param", "set-option",
      "set-info",   "mata-script", "exit",           "if",
      "cond",       "else",        "lambda",         "loop",
      "recur",      "do",          "and",            "or",
      "as",         "witness",     "get-option",     "get-info",
      "print",      "write",       "push",           "pop",
      "reset",      "inputs",      "nfa:literal",    "nft:literal",
  };
  return name.find(':') != std::string_view::npos || names.contains(name) ||
         core_arity(name).has_value();
}

/// The values of '--param=NAME=VALUE' options, given as 'NAME=VALUE'.
inline std::map<std::string, std::string>
parse_params(const std::vector<std::string> &given) {
  std::map<std::string, std::string> params{};
  for (const std::string &param : given) {
    const auto eq{param.find('=')};
    if (eq == std::string::npos || eq == 0) {
      throw std::invalid_argument("--param=" + param +
                                  ": expected --param=NAME=VALUE");
    }
    if (!params.emplace(param.substr(0, eq), param.substr(eq + 1)).second) {
      throw std::invalid_argument("--param=" + param + ": '" +
                                  param.substr(0, eq) + "' is given twice");
    }
  }
  return params;
}

/// Whether @p program is run as Mata Script rather than as a '.emp' program.
inline bool is_script(std::string_view program) {
  return program.ends_with(".matasc");
}

template <typename A> struct Value;
template <typename A>
using List = std::shared_ptr<const std::vector<Value<A>>>;
/// An operation or a function given by its name.
struct Function {
  std::string name;
  bool operator==(const Function &) const = default;
};

template <typename A> struct Value {
  std::variant<bool, std::int64_t, std::string, std::shared_ptr<const A>,
               List<A>, Function>
      data{false};
};

/// A script run on @p Library: Script{library, files, params}.run(source)
/// gives the exit status, 0 or 1 when an assertion failed, and throws on an
/// error.
template <typename A> class Script {
public:
  Script(Library<A> library, std::vector<std::string> files,
         std::map<std::string, std::string> params)
      : library_(std::move(library)), files_(std::move(files)),
        params_(std::move(params)) {}

  int run(std::string_view source) {
    const std::vector<Node> forms{detail::Reader{source}.forms()};
    check(forms);
    scopes_.assign(1, {});
    for (const auto &[name, value] : param_values_) {
      scopes_[0].emplace(name, value);
    }
    bool loaded{false};
    for (const Node &form : forms) {
      const std::string_view head{form.head()};
      if (head == "mata-script" || head == "set-info" ||
          head.starts_with("declare-")) {
        continue;
      }
      if (head == "set-option") {
        apply_option(form);
        continue;
      }
      if (!loaded) {
        load_inputs();
        loaded = true;
      }
      if (head == "exit") {
        break;
      }
      if (head == "define") {
        define(form);
      } else {
        evaluate(form);
      }
    }
    if (!loaded) {
      load_inputs();
    }
    return assertion_failed_ ? 1 : 0;
  }

private:
  using V = Value<A>;
  using Automaton = std::shared_ptr<const A>;

  struct Input {
    const Node *form;
    std::string name;
    bool rest;
  };

  Library<A> library_;
  std::vector<std::string> files_;
  std::map<std::string, std::string> params_;

  // Found by check().
  std::vector<Input> inputs_{};
  std::map<std::string, V> param_values_{};
  std::vector<std::set<std::string>> bound_{};

  std::vector<std::map<std::string, V>> scopes_{};
  std::set<std::string> labels_{};
  std::size_t quiet_{0};
  bool repeat_auto_{false};
  bool time_operations_{false};
  bool assertion_failed_{false};
  /// The time spent repeating the bodies of time forms and printing their
  /// records, which an enclosing time form does not count.
  bench::Seconds repeated_{0};

  // ---- The check before anything runs.

  void check(const std::vector<Node> &forms) {
    bound_.assign(1, {});
    bool declarations_open{true};
    bool rest_declared{false};
    for (std::size_t i{0}; i < forms.size(); ++i) {
      const Node &form{forms[i]};
      const std::string_view head{form.head()};
      if (head == "mata-script") {
        if (i != 0) {
          form.fail("the header 'mata-script' must be the first form");
        }
        check_header(form);
      } else if (head == "set-option") {
        check_option(form);
      } else if (head == "set-info") {
        if (form.items.size() != 3 || !form.items[1].is(Node::Kind::Keyword)) {
          form.fail("set-info takes a keyword and a value");
        }
      } else if (head.starts_with("declare-")) {
        if (!declarations_open) {
          form.fail("declarations must come before every other form except "
                    "set-option and set-info");
        }
        if (rest_declared) {
          form.fail("'declare-inputs' must come last");
        }
        rest_declared = check_declaration(form);
      } else {
        declarations_open = false;
        if (head == "define") {
          check_define(form);
        } else if (head == "exit") {
          if (form.items.size() != 1) {
            form.fail("exit takes no arguments");
          }
        } else {
          check_expression(form);
        }
      }
    }
    for (const auto &[name, value] : params_) {
      if (!param_values_.contains(name)) {
        throw std::invalid_argument("--param=" + name +
                                    "=…: the script declares no parameter '" +
                                    name + "'");
      }
    }
    check_files();
  }

  /// Rejects files no declaration takes, and, of a library that loads one
  /// automaton per file, too few files.
  void check_files() const {
    if (inputs_.empty()) {
      if (!files_.empty()) {
        throw std::invalid_argument("the script declares no inputs, but " +
                                    std::to_string(files_.size()) +
                                    " are given");
      }
      return;
    }
    if (!library_.one_per_file) {
      return; // a file may hold several automata: known once loaded
    }
    const bool rest{inputs_.back().rest};
    const std::size_t singles{inputs_.size() - (rest ? 1 : 0)};
    if (singles > files_.size() || (!rest && singles < files_.size())) {
      throw std::invalid_argument(
          "the script declares " + std::to_string(singles) + " input" +
          (singles == 1 ? "" : "s") + (rest ? " and more" : "") + ", but " +
          std::to_string(files_.size()) + " are given");
    }
  }

  static void check_header(const Node &form) {
    if (form.items.size() < 2 || !form.items[1].is(Node::Kind::String)) {
      form.fail("the header needs the version of the script, as "
                "(mata-script \"0.1.0\")");
    }
    const Node &version{form.items[1]};
    std::array<unsigned long, 3> parts{};
    const char *next{version.text.data()};
    const char *const end{next + version.text.size()};
    for (std::size_t i{0}; i < parts.size(); ++i) {
      const auto [stop, error] = std::from_chars(next, end, parts[i]);
      if (error != std::errc{} ||
          (i + 1 < parts.size() ? stop == end || *stop != '.' : stop != end)) {
        version.fail("'" + version.text + "' is not a version MAJOR.MINOR.PATCH");
      }
      next = stop + 1;
    }
    if (parts[0] != 0 || parts[1] != 1) {
      version.fail("the script needs Mata Script " + version.text +
                   "; this interpreter runs Mata Script 0.1.x");
    }
    for (std::size_t i{2}; i < form.items.size(); i += 2) {
      const Node &keyword{form.items[i]};
      if (!keyword.is(Node::Kind::Keyword) || i + 1 == form.items.size()) {
        keyword.fail("the header takes :requires (…) and :profile core");
      }
      const Node &value{form.items[i + 1]};
      if (keyword.text == "requires") {
        if (!value.is(Node::Kind::List)) {
          value.fail(":requires takes a list of names");
        }
      } else if (keyword.text == "profile") {
        if (!value.is(Node::Kind::Name) || value.text != "core") {
          value.fail("'core' is the only profile");
        }
      } else {
        keyword.fail("the header takes :requires (…) and :profile core");
      }
    }
  }

  static void check_option(const Node &form) {
    if (form.items.size() != 3 || !form.items[1].is(Node::Kind::Keyword)) {
      form.fail("set-option takes a keyword and a value");
    }
    const std::string &option{form.items[1].text};
    const Node &value{form.items[2]};
    if (option == "time-repeat") {
      if (!value.is(Node::Kind::String) ||
          (value.text != "once" && value.text != "auto")) {
        value.fail(":time-repeat is \"once\" or \"auto\"");
      }
    } else if (option == "time-operations") {
      if (!value.is(Node::Kind::Bool)) {
        value.fail(":time-operations is true or false");
      }
    } else if (option != "alphabet") {
      form.items[1].fail("option ':" + option +
                         "' is not supported by this interpreter");
    }
  }

  /// Whether the declaration is a declare-inputs.
  bool check_declaration(const Node &form) {
    const std::string_view head{form.head()};
    const bool param{head == "declare-param"};
    if (head != "declare-input" && head != "declare-inputs" && !param) {
      form.items[0].fail("unknown declaration '" + std::string{head} + "'");
    }
    if (form.items.size() != 3 && !(param && form.items.size() == 4)) {
      form.fail(std::string{head} + " takes a name and a sort" +
                (param ? " and an optional default" : ""));
    }
    const Node &name{form.items[1]};
    check_bindable(name);
    const Node &sort{form.items[2]};
    if (param) {
      check_param(form);
    } else {
      const Node *element{&sort};
      if (head == "declare-inputs") {
        if (!sort.is(Node::Kind::List) || sort.items.size() != 2 ||
            !sort.items[0].is(Node::Kind::Name) ||
            sort.items[0].text != "List") {
          sort.fail("declare-inputs needs a list of Nfa, Nft, or Automaton");
        }
        element = &sort.items[1];
      }
      if (!element->is(Node::Kind::Name) ||
          (element->text != "Nfa" && element->text != "Nft" &&
           element->text != "Automaton")) {
        element->fail("an input is an Nfa, an Nft, or an Automaton");
      }
      if (element->text == "Nft" && !library_.transducers) {
        element->fail("sort 'Nft' is not supported by this interpreter");
      }
      inputs_.push_back({&form, name.text, head == "declare-inputs"});
    }
    bound_.back().insert(name.text);
    return head == "declare-inputs";
  }

  void check_param(const Node &form) {
    const std::string &name{form.items[1].text};
    const Node &sort{form.items[2]};
    if (!sort.is(Node::Kind::Name) ||
        (sort.text != "String" && sort.text != "Int" && sort.text != "Bool")) {
      sort.fail("a parameter is a String, an Int, or a Bool");
    }
    const auto given{params_.find(name)};
    if (given != params_.end()) {
      param_values_[name] = parse_param(form, given->second);
    } else if (form.items.size() == 4) {
      const Node &fallback{form.items[3]};
      const bool fits{
          (sort.text == "String" && fallback.is(Node::Kind::String)) ||
          (sort.text == "Int" && fallback.is(Node::Kind::Integer)) ||
          (sort.text == "Bool" && fallback.is(Node::Kind::Bool))};
      if (!fits) {
        fallback.fail("the default of '" + name + "' must be a literal " +
                      sort.text);
      }
      param_values_[name] = evaluate_literal(fallback);
    } else {
      form.fail("parameter '" + name + "' needs a value: --param=" + name +
                "=…");
    }
  }

  static V parse_param(const Node &form, const std::string &text) {
    const std::string &name{form.items[1].text};
    const std::string &sort{form.items[2].text};
    if (sort == "String") {
      return V{text};
    }
    if (sort == "Bool") {
      if (text != "true" && text != "false") {
        form.fail("--param=" + name + "=" + text +
                  ": not a Bool; use true or false");
      }
      return V{text == "true"};
    }
    std::int64_t value{};
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} ||
        end != text.data() + text.size()) {
      form.fail("--param=" + name + "=" + text + ": not an Int");
    }
    return V{value};
  }

  void check_bindable(const Node &name) {
    if (!name.is(Node::Kind::Name)) {
      name.fail("expected a name");
    }
    if (reserved(name.text)) {
      name.fail("'" + name.text + "' is reserved");
    }
    if (bound_.back().contains(name.text)) {
      name.fail("'" + name.text + "' is already defined");
    }
  }

  bool is_bound(const std::string &name) const {
    for (const std::set<std::string> &scope : bound_) {
      if (scope.contains(name)) {
        return true;
      }
    }
    return false;
  }

  void check_define(const Node &form) {
    if (form.items.size() < 2 || form.items[1].is(Node::Kind::List)) {
      form.fail("a portable core script cannot define a function");
    }
    if (form.items.size() != 3 && form.items.size() != 4) {
      form.fail("define takes a name, an optional sort, and a value");
    }
    check_bindable(form.items[1]);
    if (form.items.size() == 4) {
      check_sort(form.items[2]);
    }
    check_expression(form.items.back());
    bound_.back().insert(form.items[1].text);
  }

  static void check_sort(const Node &sort) {
    static const std::set<std::string_view> names{
        "Nfa", "Nft", "Automaton", "Bool", "Int", "String"};
    if (sort.is(Node::Kind::Name) && names.contains(sort.text)) {
      return;
    }
    if (sort.is(Node::Kind::List) && sort.items.size() == 2 &&
        sort.items[0].is(Node::Kind::Name) && sort.items[0].text == "List") {
      check_sort(sort.items[1]);
      return;
    }
    sort.fail("unknown sort");
  }

  /// Rejects a function name that is not in the subset or not supported.
  void check_function(const Node &name) const {
    if (const Operation *operation{find_operation(name.text)}) {
      if (!supports(library_, *operation)) {
        name.fail("operation '" + name.text +
                  "' is not supported by this interpreter");
      }
      return;
    }
    if (core_arity(name.text)) {
      return;
    }
    if (is_bound(name.text)) {
      name.fail("'" + name.text +
                "' is a value: a portable core script has no functions");
    }
    if (name.text.find(':') != std::string::npos || reserved(name.text)) {
      name.fail("operation '" + name.text +
                "' is not supported by this interpreter");
    }
    name.fail("unknown function '" + name.text + "'");
  }

  static Arity arity_of(const std::string &name) {
    if (const Operation *operation{find_operation(name)}) {
      return {operation->arity,
              operation->folded ? any_number : operation->arity};
    }
    return *core_arity(name);
  }

  static void check_arity(const std::string &name, std::size_t count,
                          const Node &at) {
    const Arity arity{arity_of(name)};
    if (count < arity.min || count > arity.max) {
      std::string expected{std::to_string(arity.min)};
      if (arity.max == any_number) {
        expected += " or more";
      } else if (arity.max != arity.min) {
        expected += " to " + std::to_string(arity.max);
      }
      at.fail("'" + name + "' takes " + expected + " arguments, not " +
              std::to_string(count));
    }
  }

  /// An application of the function @p call.items[0] to @p leading values
  /// and the positional arguments of @p call, then its keywords.
  void check_application(const Node &call, std::size_t leading) {
    const Node &head{call.items[0]};
    check_function(head);
    const bool operation{find_operation(head.text) != nullptr};
    std::size_t positional{leading};
    std::size_t i{1};
    for (; i < call.items.size() && !call.items[i].is(Node::Kind::Keyword);
         ++i) {
      check_expression(call.items[i]);
      ++positional;
    }
    check_arity(head.text, positional, call);
    for (; i < call.items.size(); i += 2) {
      const Node &keyword{call.items[i]};
      if (!keyword.is(Node::Kind::Keyword)) {
        keyword.fail("a positional argument after the keywords");
      }
      if (i + 1 == call.items.size()) {
        keyword.fail("the keyword ':" + keyword.text + "' needs a value");
      }
      if (!operation) {
        keyword.fail("'" + head.text + "' takes no keyword ':" +
                     keyword.text + "'");
      }
      check_expression(call.items[i + 1]);
      std::cerr << "warning: " << keyword.line << ":" << keyword.column
                << ": hint ':" << keyword.text << "' of '" << head.text
                << "' is not known to this interpreter; ignored" << std::endl;
    }
  }

  void check_expression(const Node &expression) {
    switch (expression.kind) {
    case Node::Kind::Integer:
    case Node::Kind::String:
    case Node::Kind::Bool:
      return;
    case Node::Kind::None:
      expression.fail("'none' is not supported by this interpreter");
    case Node::Kind::Input:
      expression.fail("input references are not supported by this "
                      "interpreter; declare the inputs");
    case Node::Kind::Keyword:
      expression.fail("unexpected keyword ':" + expression.text + "'");
    case Node::Kind::Name:
      if (is_bound(expression.text)) {
        return;
      }
      if (!reserved(expression.text)) {
        expression.fail("unknown name '" + expression.text + "'");
      }
      check_function(expression);
      return;
    case Node::Kind::List:
      break;
    }
    if (expression.items.empty()) {
      expression.fail("empty application");
    }
    const Node &head{expression.items[0]};
    if (!head.is(Node::Kind::Name)) {
      head.fail("an application starts with the name of an operation or a "
                "function");
    }
    if (head.text == "let") {
      check_let(expression);
    } else if (head.text == "->") {
      check_pipeline(expression);
    } else if (head.text == "time") {
      if (expression.items.size() < 3) {
        expression.fail("time needs a label and an expression");
      }
      for (std::size_t i{1}; i < expression.items.size(); ++i) {
        check_expression(expression.items[i]);
      }
    } else if (head.text == "define" || head.text.starts_with("declare-") ||
               head.text == "set-option" || head.text == "set-info" ||
               head.text == "mata-script" || head.text == "exit") {
      head.fail("'" + head.text + "' is allowed only at the top level");
    } else {
      check_application(expression, 0);
    }
  }

  void check_let(const Node &let) {
    if (let.items.size() < 3 || !let.items[1].is(Node::Kind::List) ||
        let.items[1].items.empty()) {
      let.fail("let takes bindings ((name value)…) and a body");
    }
    bound_.emplace_back();
    for (const Node &binding : let.items[1].items) {
      if (!binding.is(Node::Kind::List) || binding.items.size() != 2) {
        binding.fail("a binding of let is (name value)");
      }
      check_expression(binding.items[1]);
      check_bindable(binding.items[0]);
      bound_.back().insert(binding.items[0].text);
    }
    check_body(let, 2);
    bound_.pop_back();
  }

  /// Definitions, then one expression or more, from @p first on.
  void check_body(const Node &form, std::size_t first) {
    std::size_t i{first};
    for (; i < form.items.size() && form.items[i].head() == "define"; ++i) {
      check_define(form.items[i]);
    }
    if (i == form.items.size()) {
      form.fail("a body needs an expression after its definitions");
    }
    for (; i < form.items.size(); ++i) {
      check_expression(form.items[i]);
    }
  }

  void check_pipeline(const Node &pipeline) {
    if (pipeline.items.size() < 2) {
      pipeline.fail("-> needs a value");
    }
    check_expression(pipeline.items[1]);
    for (std::size_t i{2}; i < pipeline.items.size(); ++i) {
      const Node &step{pipeline.items[i]};
      if (step.is(Node::Kind::Name)) {
        check_function(step);
        check_arity(step.text, 1, step);
      } else if (step.is(Node::Kind::List) && !step.items.empty() &&
                 step.items[0].is(Node::Kind::Name) &&
                 step.items[0].text != "let" && step.items[0].text != "->" &&
                 step.items[0].text != "time") {
        check_application(step, 1);
      } else {
        step.fail("a step of -> applies an operation or a function");
      }
    }
  }

  // ---- Running.

  void apply_option(const Node &form) {
    const std::string &option{form.items[1].text};
    if (option == "time-repeat") {
      repeat_auto_ = form.items[2].text == "auto";
    } else if (option == "time-operations") {
      time_operations_ = form.items[2].boolean;
    }
  }

  void load_inputs() {
    if (inputs_.empty()) {
      return;
    }
    const auto start{bench::Clock::now()};
    std::vector<A> loaded{library_.load(files_)};
    if (time_operations_) {
      record_repeatable("parsing", bench::Clock::now() - start);
    }
    if (library_.one_per_file && loaded.size() != files_.size()) {
      throw std::runtime_error("loaded " + std::to_string(loaded.size()) +
                               " automata from " +
                               std::to_string(files_.size()) + " files");
    }
    std::size_t next{0};
    for (const Input &input : inputs_) {
      if (input.rest) {
        auto rest{std::make_shared<std::vector<V>>()};
        for (; next < loaded.size(); ++next) {
          rest->push_back(automaton(std::move(loaded[next])));
        }
        scopes_[0].emplace(input.name, V{List<A>{std::move(rest)}});
        continue;
      }
      if (next == loaded.size()) {
        input.form->fail("no input left for '" + input.name +
                         "': the inputs hold " +
                         std::to_string(loaded.size()) + " automata");
      }
      scopes_[0].emplace(input.name, automaton(std::move(loaded[next++])));
    }
    if (next < loaded.size()) {
      throw std::invalid_argument(
          "the inputs hold " + std::to_string(loaded.size()) +
          " automata, of which the declarations take " + std::to_string(next));
    }
  }

  static V automaton(A &&aut) {
    return V{std::make_shared<const A>(std::move(aut))};
  }

  static V evaluate_literal(const Node &literal) {
    switch (literal.kind) {
    case Node::Kind::Integer:
      return V{literal.integer};
    case Node::Kind::String:
      return V{literal.text};
    default:
      return V{literal.boolean};
    }
  }

  void define(const Node &form) {
    const V value{evaluate(form.items.back())};
    if (form.items.size() == 4 && !fits(value, form.items[2])) {
      form.items.back().fail("the value of '" + form.items[1].text +
                             "' is a " + sort_of(value) + ", not of its sort");
    }
    scopes_.back().emplace(form.items[1].text, value);
  }

  static bool fits(const V &value, const Node &sort) {
    if (sort.is(Node::Kind::List)) {
      const auto *list{std::get_if<List<A>>(&value.data)};
      if (list == nullptr) {
        return false;
      }
      for (const V &element : **list) {
        if (!fits(element, sort.items[1])) {
          return false;
        }
      }
      return true;
    }
    if (sort.text == "Bool") {
      return std::holds_alternative<bool>(value.data);
    }
    if (sort.text == "Int") {
      return std::holds_alternative<std::int64_t>(value.data);
    }
    if (sort.text == "String") {
      return std::holds_alternative<std::string>(value.data);
    }
    return std::holds_alternative<Automaton>(value.data);
  }

  static std::string sort_of(const V &value) {
    static constexpr std::array<std::string_view, 6> sorts{
        "Bool", "Int", "String", "Automaton", "List", "Function"};
    return std::string{sorts[value.data.index()]};
  }

  V evaluate(const Node &expression) {
    switch (expression.kind) {
    case Node::Kind::Name:
      for (auto scope{scopes_.rbegin()}; scope != scopes_.rend(); ++scope) {
        const auto it{scope->find(expression.text)};
        if (it != scope->end()) {
          return it->second;
        }
      }
      return V{Function{expression.text}};
    case Node::Kind::List:
      break;
    default:
      return evaluate_literal(expression);
    }
    const std::string &head{expression.items[0].text};
    if (head == "let") {
      return evaluate_let(expression);
    }
    if (head == "->") {
      return evaluate_pipeline(expression);
    }
    if (head == "time") {
      return evaluate_time(expression);
    }
    return apply(head, arguments(expression, {}), expression);
  }

  /// @p leading, then the positional arguments of @p call evaluated; the
  /// keywords are hints, ignored with a warning by check().
  std::vector<V> arguments(const Node &call, std::vector<V> leading) {
    for (std::size_t i{1};
         i < call.items.size() && !call.items[i].is(Node::Kind::Keyword); ++i) {
      leading.push_back(evaluate(call.items[i]));
    }
    return leading;
  }

  V evaluate_let(const Node &let) {
    scopes_.emplace_back();
    struct Pop {
      std::vector<std::map<std::string, V>> &scopes;
      ~Pop() { scopes.pop_back(); }
    } pop{scopes_};
    for (const Node &binding : let.items[1].items) {
      V value{evaluate(binding.items[1])};
      scopes_.back().emplace(binding.items[0].text, std::move(value));
    }
    V result{};
    for (std::size_t i{2}; i < let.items.size(); ++i) {
      if (let.items[i].head() == "define") {
        define(let.items[i]);
      } else {
        result = evaluate(let.items[i]);
      }
    }
    return result;
  }

  V evaluate_pipeline(const Node &pipeline) {
    V value{evaluate(pipeline.items[1])};
    for (std::size_t i{2}; i < pipeline.items.size(); ++i) {
      const Node &step{pipeline.items[i]};
      if (step.is(Node::Kind::Name)) {
        value = apply(step.text, {std::move(value)}, step);
      } else {
        std::vector<V> leading{};
        leading.push_back(std::move(value));
        value = apply(step.items[0].text, arguments(step, std::move(leading)),
                      step);
      }
    }
    return value;
  }

  V evaluate_time(const Node &time) {
    const Node &label_node{time.items[1]};
    const std::string label{string_of(evaluate(label_node), label_node,
                                      "the label of time")};
    const auto body = [&] {
      V value{};
      for (std::size_t i{2}; i < time.items.size(); ++i) {
        value = evaluate(time.items[i]);
      }
      return value;
    };
    if (quiet_ > 0) {
      return body();
    }
    // A nested time's repetitions are not part of this one's body.
    const bench::Seconds repeated_before{repeated_};
    const auto start{bench::Clock::now()};
    V value{body()};
    const auto end{bench::Clock::now()};
    bench::Seconds seconds{end - start - (repeated_ - repeated_before)};
    if (repeat_auto_) {
      // Values are immutable, so evaluating the body again gives the same
      // value; only the first evaluation prints.
      const detail::Quiet quiet{quiet_};
      seconds = bench::settle(seconds, [&] { body(); });
    }
    record_time(label, seconds, label_node);
    repeated_ += bench::Clock::now() - end;
    return value;
  }

  void emit(const std::string &text) {
    if (quiet_ == 0) {
      std::cout << text << std::flush;
    }
  }

  void claim(const std::string &label, const Node &at) {
    if (label.find('\n') != std::string::npos) {
      at.fail("a record label spans lines");
    }
    if (!labels_.insert(label).second) {
      at.fail("the record label '" + label +
              "' is already printed; give each record its own label");
    }
  }

  void record_time(const std::string &label, bench::Seconds seconds,
                   const Node &at) {
    claim(label, at);
    bench::detail::print_seconds(label, seconds);
  }

  /// A record of :time-operations; a repeated label gets '#2', '#3', ….
  void record_repeatable(const std::string &label, bench::Seconds seconds) {
    std::string unique{label};
    for (std::size_t count{2}; labels_.contains(unique); ++count) {
      unique = label + "#" + std::to_string(count);
    }
    labels_.insert(unique);
    bench::detail::print_seconds(unique, seconds);
  }

  /// Calls the library with its output silenced; timed as @p name under
  /// :time-operations.
  template <typename F> auto call(std::string_view name, F &&f) {
    const auto start{bench::Clock::now()};
    auto result{[&] {
      const detail::Silence silence{};
      return f();
    }()};
    if (time_operations_ && quiet_ == 0) {
      record_repeatable(std::string{name}, bench::Clock::now() - start);
    }
    return result;
  }

  /// Applies the function @p name, wrapping an error of the library in the
  /// place of the application.
  V apply(const std::string &name, std::vector<V> args, const Node &at) {
    try {
      check_arity(name, args.size(), at);
      if (const Operation *operation{find_operation(name)}) {
        return operate(*operation, args, at);
      }
      return core(name, std::move(args), at);
    } catch (const Error &) {
      throw;
    } catch (const std::bad_alloc &) {
      throw;
    } catch (const std::exception &error) {
      at.fail(error.what());
    }
  }

  static const A &automaton_of(const V &value, const Operation &operation,
                               std::size_t index, const Node &at) {
    const auto *aut{std::get_if<Automaton>(&value.data)};
    if (aut == nullptr) {
      at.fail("'" + std::string{operation.name} +
              "' needs an automaton as argument " + std::to_string(index + 1) +
              ", not a " + sort_of(value));
    }
    return **aut;
  }

  V operate(const Operation &operation, const std::vector<V> &args,
            const Node &at) {
    std::vector<const A *> auts{};
    const std::size_t count{operation.op == Op::ProjectTo ||
                                    operation.op == Op::ProjectOut
                                ? 1
                                : args.size()};
    for (std::size_t i{0}; i < count; ++i) {
      auts.push_back(&automaton_of(args[i], operation, i, at));
    }
    const auto fold = [&](const std::function<A(const A &, const A &)> &f) {
      return automaton(call(operation.name, [&] {
        A result{f(*auts[0], *auts[1])};
        for (std::size_t i{2}; i < auts.size(); ++i) {
          result = f(result, *auts[i]);
        }
        return result;
      }));
    };
    const auto unary = [&](const std::function<A(const A &)> &f) {
      return automaton(call(operation.name, [&] { return f(*auts[0]); }));
    };
    switch (operation.op) {
    case Op::Intersection:
      return fold(library_.intersection);
    case Op::Union:
      return fold(library_.uni);
    case Op::Concatenate:
      return fold(library_.concat);
    case Op::Compose:
      return fold(library_.compose);
    case Op::Complement:
      return unary(library_.complement);
    case Op::Determinize:
      return unary(library_.determinize);
    case Op::Minimize:
      return unary(library_.minimize);
    case Op::Trim:
      return unary(library_.trim);
    case Op::Invert:
      return unary(library_.invert);
    case Op::Empty:
      return V{call(operation.name,
                    [&] { return library_.is_empty(*auts[0]); })};
    case Op::Included:
      return V{call(operation.name, [&] {
        return library_.is_included(*auts[0], *auts[1]);
      })};
    case Op::Equivalent:
      return V{call(operation.name, [&] {
        return library_.is_included(*auts[0], *auts[1]) &&
               library_.is_included(*auts[1], *auts[0]);
      })};
    case Op::States:
    case Op::Transitions: {
      const auto [states, transitions] =
          call(operation.name, [&] { return library_.size(*auts[0]); });
      return V{static_cast<std::int64_t>(
          operation.op == Op::States ? states : transitions)};
    }
    case Op::Apply:
      return automaton(call(operation.name, [&] {
        return library_.image(*auts[1], *auts[0]);
      }));
    case Op::ProjectTo:
    case Op::ProjectOut: {
      // Of two levels, keeping level 0 is the domain, level 1 the range.
      const auto *levels{std::get_if<List<A>>(&args[1].data)};
      const std::int64_t *level{
          levels != nullptr && (*levels)->size() == 1
              ? std::get_if<std::int64_t>(&(**levels)[0].data)
              : nullptr};
      if (level == nullptr || (*level != 0 && *level != 1)) {
        at.fail("'" + std::string{operation.name} +
                "' takes the levels (list 0) or (list 1)");
      }
      const bool domain{(*level == 0) == (operation.op == Op::ProjectTo)};
      return unary(domain ? library_.domain : library_.range);
    }
    case Op::ToNfa:
      // A library's language is its transducer type: no call.
      return args[0];
    }
    at.fail("operation '" + std::string{operation.name} + "' cannot be run");
  }

  static const std::string &string_of(const V &value, const Node &at,
                                      const std::string &what) {
    const auto *text{std::get_if<std::string>(&value.data)};
    if (text == nullptr) {
      at.fail(what + " must be a String, not a " + sort_of(value));
    }
    return *text;
  }

  static std::int64_t int_of(const V &value, const Node &at,
                             const std::string &what) {
    const auto *number{std::get_if<std::int64_t>(&value.data)};
    if (number == nullptr) {
      at.fail(what + " must be an Int, not a " + sort_of(value));
    }
    return *number;
  }

  static bool bool_of(const V &value, const Node &at, const std::string &what) {
    const auto *verdict{std::get_if<bool>(&value.data)};
    if (verdict == nullptr) {
      at.fail(what + " must be a Bool, not a " + sort_of(value));
    }
    return *verdict;
  }

  static const std::vector<V> &list_of(const V &value, const Node &at,
                                       const std::string &what) {
    const auto *list{std::get_if<List<A>>(&value.data)};
    if (list == nullptr) {
      at.fail(what + " must be a List, not a " + sort_of(value));
    }
    return **list;
  }

  static std::string show(const V &value, const Node &at, bool nested) {
    return std::visit(
        [&](const auto &data) -> std::string {
          using T = std::decay_t<decltype(data)>;
          if constexpr (std::is_same_v<T, bool>) {
            return data ? "true" : "false";
          } else if constexpr (std::is_same_v<T, std::int64_t>) {
            return std::to_string(data);
          } else if constexpr (std::is_same_v<T, std::string>) {
            if (!nested) {
              return data;
            }
            std::string text{};
            for (const char c : data) {
              text += c == '\n' ? std::string{"\\n"} : std::string(1, c);
            }
            return text;
          } else if constexpr (std::is_same_v<T, Automaton>) {
            at.fail("to-string of an automaton is not supported by this "
                    "interpreter");
          } else if constexpr (std::is_same_v<T, List<A>>) {
            std::string text{"("};
            for (const V &element : *data) {
              text += (text.size() > 1 ? " " : "") + show(element, at, true);
            }
            return text + ")";
          } else {
            return data.name;
          }
        },
        value.data);
  }

  static bool equal(const V &lhs, const V &rhs, const Node &at) {
    if (lhs.data.index() != rhs.data.index()) {
      at.fail("'=' compares values of one sort, not a " + sort_of(lhs) +
              " and a " + sort_of(rhs));
    }
    if (const auto *list{std::get_if<List<A>>(&lhs.data)}) {
      const std::vector<V> &other{*std::get<List<A>>(rhs.data)};
      if ((*list)->size() != other.size()) {
        return false;
      }
      for (std::size_t i{0}; i < other.size(); ++i) {
        if (!equal((**list)[i], other[i], at)) {
          return false;
        }
      }
      return true;
    }
    if (std::holds_alternative<Automaton>(lhs.data)) {
      at.fail("'=' does not compare automata; use nfa:equivalent?");
    }
    return lhs.data == rhs.data;
  }

  V core(const std::string &name, std::vector<V> args, const Node &at) {
    if (name == "concat") {
      std::string text{};
      for (const V &arg : args) {
        text += string_of(arg, at, "an argument of concat");
      }
      return V{std::move(text)};
    }
    if (name == "to-string") {
      return V{show(args[0], at, false)};
    }
    if (name == "not") {
      return V{!bool_of(args[0], at, "the argument of not")};
    }
    if (name == "=") {
      return V{equal(args[0], args[1], at)};
    }
    if (name == "+" || name == "-" || name == "<") {
      const std::int64_t lhs{int_of(args[0], at, "an operand of " + name)};
      const std::int64_t rhs{int_of(args[1], at, "an operand of " + name)};
      if (name == "<") {
        return V{lhs < rhs};
      }
      std::int64_t result{};
      if (name == "+" ? __builtin_add_overflow(lhs, rhs, &result)
                      : __builtin_sub_overflow(lhs, rhs, &result)) {
        at.fail("integer overflow");
      }
      return V{result};
    }
    if (name == "list") {
      return V{List<A>{std::make_shared<const std::vector<V>>(std::move(args))}};
    }
    if (name == "list:length") {
      return V{static_cast<std::int64_t>(
          list_of(args[0], at, "the argument of list:length").size())};
    }
    if (name == "list:nth") {
      const std::vector<V> &list{list_of(args[0], at, "the list of list:nth")};
      const std::int64_t index{int_of(args[1], at, "the index of list:nth")};
      if (index < 0 || static_cast<std::size_t>(index) >= list.size()) {
        at.fail("list:nth index " + std::to_string(index) +
                " out of bounds of a list of " + std::to_string(list.size()));
      }
      return list[static_cast<std::size_t>(index)];
    }
    if (name == "list:take" || name == "list:drop") {
      const std::vector<V> &list{list_of(args[0], at, "the list of " + name)};
      const std::int64_t count{int_of(args[1], at, "the count of " + name)};
      if (count < 0) {
        at.fail(name + " needs a non-negative count");
      }
      const auto split{list.begin() +
                       static_cast<std::ptrdiff_t>(std::min<std::size_t>(
                           static_cast<std::size_t>(count), list.size()))};
      return V{List<A>{std::make_shared<const std::vector<V>>(
          name == "list:take" ? std::vector<V>(list.begin(), split)
                              : std::vector<V>(split, list.end()))}};
    }
    if (name == "list:reduce") {
      const auto *function{std::get_if<Function>(&args[0].data)};
      if (function == nullptr) {
        at.fail("the first argument of list:reduce must be an operation or "
                "a function, not a " + sort_of(args[0]));
      }
      const std::vector<V> &list{list_of(args[1], at, "the list of list:reduce")};
      if (list.empty()) {
        at.fail("list:reduce of an empty list");
      }
      V result{list[0]};
      for (std::size_t i{1}; i < list.size(); ++i) {
        result = apply(function->name, {std::move(result), list[i]}, at);
      }
      return result;
    }
    if (name == "check") {
      const bool verdict{bool_of(args.back(), at, "the condition of check")};
      if (quiet_ == 0) {
        std::string line{verdict ? "true\n" : "false\n"};
        if (args.size() == 2) {
          const std::string &label{
              string_of(args[0], at, "the label of check")};
          claim(label, at);
          line = label + ": " + line;
        }
        emit(line);
      }
      return args.back();
    }
    if (name == "assert") {
      if (!bool_of(args[0], at, "the condition of assert") && quiet_ == 0) {
        assertion_failed_ = true;
        std::cerr << "assertion failed at " << at.line << ":" << at.column
                  << std::endl;
      }
      return args[0];
    }
    if (name == "echo") {
      emit(string_of(args[0], at, "the argument of echo") + "\n");
      return args[0];
    }
    at.fail("unknown function '" + name + "'");
  }
};

/// Runs the script in the file @p path on @p library; the exit status, 0, or
/// 1 when an assertion failed. Throws on an error.
template <typename A>
int run_file(const std::string &path, Library<A> library,
             std::vector<std::string> files,
             std::map<std::string, std::string> params) {
  std::ifstream input{path};
  if (!input) {
    throw std::runtime_error("could not open file " + path);
  }
  std::ostringstream source{};
  source << input.rdbuf();
  Script<A> script{std::move(library), std::move(files), std::move(params)};
  return script.run(source.str());
}

} // namespace matasc

#endif
