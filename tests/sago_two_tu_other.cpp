#include <afterhours/vendor/sago/platform_folders.h>

#include <string>

std::string sago_other_documents() { return sago::getDocumentsFolder(); }
std::string sago_other_data_home() { return sago::getDataHome(); }
