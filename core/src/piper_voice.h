// The temporary Piper voice, tr_TR-fahrettin-medium. This file and piper_voice.cpp are deleted together with it.
#pragma once

#include <memory>
#include <string>

#include "voice.h"

namespace wrenvox {

// Loads the folder that tools/prepare_piper_voice.py writes. A run uses `threads` threads. If something is missing,
// returns nullptr, and *error says what.
std::unique_ptr<Voice> LoadPiperVoice(const std::string& voice_dir, int threads, std::string* error);

}  // namespace wrenvox
