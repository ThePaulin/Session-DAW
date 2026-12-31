#pragma once

#include "PictureMedia.h"

namespace daw {

class MacPictureDecoder {
public:
    MacPictureDecoder();
    ~MacPictureDecoder();
    bool decode(const std::shared_ptr<const PictureSource>&, Frame first, Frame count,
                std::vector<juce::Image>&, const std::atomic_bool& cancelled);

private:
    struct Native;
    std::unique_ptr<Native> native;
};

} // namespace daw
