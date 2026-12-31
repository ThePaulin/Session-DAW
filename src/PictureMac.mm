#import <AVFoundation/AVFoundation.h>
#import <CoreGraphics/CoreGraphics.h>

#include "PictureMac.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>

namespace daw {
namespace {
using namespace std::chrono_literals;

juce::Image previewImage(CGImageRef source)
{
    if (!source)
        return {};
    const auto width = static_cast<int>(CGImageGetWidth(source));
    const auto height = static_cast<int>(CGImageGetHeight(source));
    if (width <= 0 || height <= 0 || width > 480 || height > 270)
        return {};
    juce::Image image(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
    const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::writeOnly);
    auto colour = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const auto format = static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) | kCGBitmapByteOrder32Little;
    auto canvas = CGBitmapContextCreate(pixels.data, width, height, 8, pixels.lineStride, colour,
                                        format);
    CGColorSpaceRelease(colour);
    if (!canvas)
        return {};
    CGContextSetBlendMode(canvas, kCGBlendModeCopy);
    CGContextDrawImage(canvas, CGRectMake(0, 0, width, height), source);
    CGContextRelease(canvas);
    return image;
}

struct Batch {
    Batch(std::vector<CMTime> values) : times(std::move(values)), frames(times.size()), outstanding(times.size()) {}
    std::vector<CMTime> times;
    std::vector<juce::Image> frames;
    std::size_t outstanding;
    std::mutex mutex;
    std::condition_variable ready;
};
} // namespace

struct MacPictureDecoder::Native {
    std::weak_ptr<const PictureSource> source;
    AVAssetImageGenerator* generator{};
};

MacPictureDecoder::MacPictureDecoder() : native(std::make_unique<Native>()) {}
MacPictureDecoder::~MacPictureDecoder() = default;

bool MacPictureDecoder::decode(const std::shared_ptr<const PictureSource>& clip, Frame first, Frame count,
                              std::vector<juce::Image>& output, const std::atomic_bool& cancelled)
{
    @autoreleasepool {
        if (native->source.lock() != clip) {
            auto* path = [NSString stringWithUTF8String:clip->picture.path.c_str()];
            if (!path)
                return false;
            auto* asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:path]
                 options:@{ AVURLAssetPreferPreciseDurationAndTimingKey: @YES }];
            native->generator = [[AVAssetImageGenerator alloc] initWithAsset:asset];
            native->generator.appliesPreferredTrackTransform = YES;
            native->generator.maximumSize = CGSizeMake(480, 270);
            native->generator.requestedTimeToleranceBefore = kCMTimeZero;
            native->generator.requestedTimeToleranceAfter = kCMTimeZero;
            native->source = clip;
        }
        auto* generator = native->generator;
        if (!generator)
            return false;

        std::vector<CMTime> times;
        auto* requested = [NSMutableArray<NSValue*> arrayWithCapacity:static_cast<NSUInteger>(count)];
        for (Frame frame = first; frame < first + count; ++frame) {
            const auto pts = clip->timestamps[static_cast<std::size_t>(frame)];
            const auto time = CMTimeMultiplyByRatio(CMTimeMake(pts, clip->timebaseDenominator),
                                                     clip->timebaseNumerator, 1);
            times.push_back(time);
            [requested addObject:[NSValue valueWithCMTime:time]];
        }
        auto batch = std::make_shared<Batch>(std::move(times));
        const auto rounding = 0.5 * clip->timebaseNumerator / clip->timebaseDenominator;
        [generator generateCGImagesAsynchronouslyForTimes:requested completionHandler:
            ^(CMTime target, CGImageRef image, CMTime picked, AVAssetImageGeneratorResult result, NSError*) {
                auto frame = result == AVAssetImageGeneratorSucceeded
                    && std::abs(CMTimeGetSeconds(CMTimeSubtract(target, picked))) <= rounding ? previewImage(image) : juce::Image{};
                const auto index = std::find_if(batch->times.begin(), batch->times.end(),
                    [target](const auto& time) { return CMTimeCompare(time, target) == 0; });
                {
                    std::lock_guard lock(batch->mutex);
                    if (index != batch->times.end())
                        batch->frames[static_cast<std::size_t>(index - batch->times.begin())] = std::move(frame);
                    --batch->outstanding;
                }
                batch->ready.notify_one();
            }];

        std::unique_lock lock(batch->mutex);
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (batch->outstanding > 0) {
            if (cancelled.load() || std::chrono::steady_clock::now() >= deadline) {
                lock.unlock();
                [generator cancelAllCGImageGeneration];
                return false;
            }
            batch->ready.wait_for(lock, 5ms);
        }
        if (!std::ranges::all_of(batch->frames, [](const auto& image) { return image.isValid(); }))
            return false;
        output = std::move(batch->frames);
        return true;
    }
}

} // namespace daw
