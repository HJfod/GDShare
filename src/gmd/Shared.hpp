#pragma once

#include <string>

/**
 * Normalizes level / list data so that DS_Dictionary can parse it.
 * Handles BOMs, stray whitespace / nullbytes, missing xml headers, missing
 * gjver attributes and the headerless format used by very old GDShare.
 * @returns true if the data was in the headerless "old" format
 */
bool handlePlistDataForParsing(std::string& str);
