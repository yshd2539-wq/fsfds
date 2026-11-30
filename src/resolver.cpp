#include "resolver.h"
#include <cstring>

bool Resolver::init(const std::string& catalog_version_found) {
    catalog_version_ = catalog_version_found;
    version_ok_ = (catalog_version_found == CATALOG_VERSION_EXPECTED);
    return version_ok_;
}
