// Our own voice: the model of training/wrenvox_train/model.py.
#pragma once

#include <memory>
#include <string>

#include "voice.h"

namespace wrenvox {

// Loads the folder that wrenvox_train.export writes. The acoustic part uses `threads` threads and the decoder one. If
// something is missing, returns nullptr, and *error says what.
std::unique_ptr<Voice> LoadWrenVoice(const std::string& voice_dir, int threads, std::string* error);

}  // namespace wrenvox
