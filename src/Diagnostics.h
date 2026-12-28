#pragma once
#include <string>

// Takes two native Windows performance snapshots one second apart.
// Returns a JSON message: {type:"diagnosticsResult", ...}.
std::string RunSystemDiagnostics();
