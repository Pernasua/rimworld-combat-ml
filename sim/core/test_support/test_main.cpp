#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <set>
#include <string>
#include <vector>

#include "rwsim/test/test.hpp"

namespace rwsim::test {

namespace {

struct Case {
  const char* name;
  const char* file;
  int line;
  CaseFn fn;
};

std::vector<Case>& cases() {
  static std::vector<Case> all;
  return all;
}

const char* current_case = nullptr;
int current_failures = 0;

}  // namespace

Registrar::Registrar(const char* name, const char* file, int line, CaseFn fn) {
  cases().push_back({name, file, line, fn});
}

void fail(const char* file, int line, const std::string& message) {
  ++current_failures;
  std::fprintf(stderr, "%s:%d: [%s] %s\n", file, line, current_case != nullptr ? current_case : "?", message.c_str());
}

const std::string& source_dir() {
  static const std::string dir = RWSIM_SOURCE_DIR;
  return dir;
}

std::string source_path(std::string_view relative) { return source_dir() + "/" + std::string(relative); }

}  // namespace rwsim::test

int main(int argc, char** argv) {
  using rwsim::test::Case;
  bool list = false;
  std::vector<std::string> filters;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--list") == 0) {
      list = true;
    } else {
      filters.emplace_back(argv[i]);
    }
  }

  std::vector<Case> all = rwsim::test::cases();
  std::sort(all.begin(), all.end(), [](const Case& a, const Case& b) {
    const int by_file = std::strcmp(a.file, b.file);
    return by_file != 0 ? by_file < 0 : a.line < b.line;
  });
  std::set<std::string> names;
  for (const Case& c : all) {
    if (!names.insert(c.name).second) {
      std::fprintf(stderr, "%s:%d: duplicate test case name \"%s\"\n", c.file, c.line, c.name);
      return 2;
    }
  }

  int run = 0;
  int failed = 0;
  for (const Case& c : all) {
    const std::string_view name = c.name;
    const bool selected = filters.empty() || std::any_of(filters.begin(), filters.end(), [&](const std::string& f) {
                            return name.find(f) != std::string_view::npos;
                          });
    if (!selected) continue;
    if (list) {
      std::printf("%s\n", c.name);
      continue;
    }
    ++run;
    rwsim::test::current_case = c.name;
    rwsim::test::current_failures = 0;
    try {
      c.fn();
    } catch (const rwsim::test::RequireFailed&) {
    } catch (const std::exception& e) {
      rwsim::test::fail(c.file, c.line, std::string("unexpected exception: ") + e.what());
    } catch (...) {
      rwsim::test::fail(c.file, c.line, "unexpected exception of an unknown type");
    }
    if (rwsim::test::current_failures > 0) ++failed;
  }
  if (list) return 0;
  if (run == 0) {
    std::fprintf(stderr, "no test case matches the filter\n");
    return 1;
  }
  std::printf("%d of %d test cases passed\n", run - failed, run);
  return failed == 0 ? 0 : 1;
}
