#pragma once

// The loudspeakers. Without one, Output::open fails and the game goes on in silence.

#include "audio/sounds.h"
#include "core/error.h"

#include <memory>
#include <string>

namespace nr::audio {

struct OutputDesc {
    bool pretend = false; // a device that nobody hears, for tests: it asks for samples at the real pace
};

class Output {
public:
    // Plays `sounds`, from a thread of its own, until destroyed; `sounds` must outlive it.
    static Result<std::unique_ptr<Output>> open(Sounds& sounds, const OutputDesc& desc = {});

    ~Output();
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    // Of the device, for people.
    std::string name() const;

private:
    struct Impl;
    explicit Output(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

} // namespace nr::audio
