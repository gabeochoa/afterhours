#include <afterhours/src/plugins/files.h>
#include <afterhours/vendor/sago/platform_folders.h>
#include <afterhours/vendor/sago/platform_folders.h>

#include <cstdio>
#include <string>

std::string sago_other_documents();
std::string sago_other_data_home();

int main() {
  int failures = 0;
  auto check = [&](bool ok, const char *what) {
    if (!ok) {
      ++failures;
      std::fprintf(stderr, "FAIL: %s\n", what);
    }
  };
  check(!sago::getDocumentsFolder().empty(), "this TU can call sago");
  check(sago::getDocumentsFolder() == sago_other_documents(),
        "two TUs agree on Documents");
  check(sago::getDataHome() == sago_other_data_home(),
        "two TUs agree on the data home");
  check(afterhours::files::get_documents_path().string() ==
            sago::getDocumentsFolder(),
        "files.cpp, the third include site, agrees too");
  check(!sago::getDesktopFolder().empty(), "Desktop is reachable directly");
  if (failures == 0)
    std::printf("sago_two_tu_test: 5/5 checks passed\n");
  return failures ? 1 : 0;
}
