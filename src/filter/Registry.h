#pragma once

#include "XvSignal/XvSigFilter.h"
#include "XvSignal/XvSigPlugin.h"

#include <string>
#include <vector>

namespace xvsig {

struct Library {
    const XvSigPlugin *plugin = nullptr;
    bool gpl = false;
};

struct Match {
    const XvSigPlugin *plugin = nullptr;
    const XvSigOperation *operation = nullptr;
};

bool isGpl(const char *license); // GPL or AGPL, but not LGPL

// Libraries that can do an operation, best first. name: empty or "auto" for all; those under the GPL
// only by name.
std::vector<Match> findOperation(int kind, const std::string &operation, const std::string &name);
// All that are present. Loads every plugin.
const std::vector<Library> &allLibraries();

// A file next to the plugins, or empty
std::string findData(const std::string &name);

// The names in the parameter description of an operation
std::vector<std::string> parameterNames(const XvSigOperation &operation);

// Tables of the libraries inside XvSignal, in Builtin.cpp
std::vector<const XvSigPlugin *> builtinPlugins();

} // namespace xvsig
