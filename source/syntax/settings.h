#pragma once

#include "sdf/scene.h"
#include "syntax/evaluator.h"
#include "syntax/parser.h"

#include <map>
#include <string>

namespace kodanuki {

/**
 * Return what a word names in a table of words, failing with a message
 * where the table does not hold it.
 *
 * @param words The table.
 * @param word The word.
 * @param message The error for a word the table does not hold.
 * @param location Where the word stands, for errors.
 */
template <typename T>
T wordIn(const std::map<std::string, T>& words, const std::string& word, const std::string& message, const Location& location);

/**
 * Run a block of fields, a setting of the shot or of the lighting, or a
 * light added to the lighting.
 *
 * @param evaluator The evaluator.
 * @param setting The setting.
 */
void runSetting(Evaluator& evaluator, const Statement& setting);

/**
 * Return a scene file with no shapes, looks or lights, and the default
 * settings.
 */
SceneFile emptySceneFile();

}
