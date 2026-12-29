#pragma once
#include "sim/mini_wave.hpp"
#include "sim/wave_jump.hpp"
#include "third_party/json.hpp"
#include <QString>
#include <QByteArray>
namespace svut::desktop {
std::vector<mini_wave::SignalHint> boundWaveHints(const QString& root,const nlohmann::json& proof,const QString& expectedRun);
mini_wave::Context waveContext(const QString& root,const nlohmann::json& proof,const QString& run,const QString& task,
                               const QString& wavePath,const QByteArray& fullVcd,const QByteArray& logDigest);
// Bind only original producer receipt, or D10's already-persisted full VCD SHA.
wave_jump::Context waveJumpContext(const QString& root,const nlohmann::json& proof,const QString& run,
   const QString& task,const QString& directory,const QString& wavePath,const QByteArray& fullVcd,
   const QByteArray& logDigest,const nlohmann::json& originalSource);
}
