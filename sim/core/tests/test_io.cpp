#include <filesystem>
#include <string>

#include <unistd.h>

#include "rwsim/core/io.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("write_file replaces a file whole and read_file reads it back") {
  const auto dir = std::filesystem::temp_directory_path() / ("rwsim_io_test_" + std::to_string(::getpid()));
  const auto path = dir / "nested" / "record.json";
  io::write_file(path, "first");
  io::write_file(path, "second");
  CHECK_EQ(io::read_file(path), std::string("second"));
  CHECK(!std::filesystem::exists(path.string() + ".tmp"));
  std::filesystem::remove_all(dir);
  CHECK_THROWS(io::read_file(dir / "missing"));
}
