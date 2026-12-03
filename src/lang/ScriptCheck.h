#pragma once

#include "Ast.h"

#include <vector>

// Catches misspelled functions and devices that still parse as plain names
// (KeeppDown, Microphone.Sahid, Keey.Esc, and the like).
std::vector<ParseError> checkScriptNames(const Program& program);

// Parse errors plus name/property errors. A non-empty result means the script
// must not be run.
std::vector<ParseError> validateScript(const Program& program);
