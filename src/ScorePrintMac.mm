#import <AppKit/AppKit.h>
#import <PDFKit/PDFKit.h>

#include <juce_core/juce_core.h>
#include <juce_core/native/juce_CFHelpers_mac.h>

#define JUCE_GRAPHICS_INCLUDE_COREGRAPHICS_HELPERS 1
#include "ScorePrint.h"

namespace daw {
using namespace juce;

Result ScoreDocument::writePDF(const File& target) const
{
    if (pages().empty())
        return Result::fail("Select an individual part before exporting.");
    TemporaryFile temporary(target);
    @autoreleasepool {
        const auto path = temporary.getFile().getFullPathName();
        auto* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.toRawUTF8()]];
        const auto documentTitle = pdfTitle(), subject = pdfSubject();
        NSDictionary* metadata = @{
            (__bridge NSString*)kCGPDFContextTitle: [NSString stringWithUTF8String:documentTitle.toRawUTF8()],
            (__bridge NSString*)kCGPDFContextSubject: [NSString stringWithUTF8String:subject.toRawUTF8()]
        };
        const auto context = CGPDFContextCreateWithURL((__bridge CFURLRef)url, nullptr, (__bridge CFDictionaryRef)metadata);
        if (!context)
            return Result::fail("Could not create the score PDF.");
        for (std::size_t index = 0; index < pages().size(); ++index) {
            const auto paper = pages()[index].paper;
            auto bounds = CGRectMake(0, 0, paper.x, paper.y);
            const auto media = [NSData dataWithBytes:&bounds length:sizeof(bounds)];
            NSDictionary* options = @{(__bridge NSString*)kCGPDFContextMediaBox: media};
            CGPDFContextBeginPage(context, (__bridge CFDictionaryRef)options);
            {
                CoreGraphicsContext drawing(context, static_cast<float>(paper.y));
                Graphics graphics(drawing);
                draw(graphics, index);
            }
            CGPDFContextEndPage(context);
        }
        CGPDFContextClose(context);
        CGContextRelease(context);
    }
    return temporary.overwriteTargetFileWithTemporary() ? Result::ok() : Result::fail("Could not save the score PDF.");
}

namespace {
Result runPrint(const ScoreDocument& document, const File& savedPDF)
{
    TemporaryFile source(".pdf");
    if (const auto result = document.writePDF(source.getFile()); result.failed())
        return result;
    @autoreleasepool {
        const auto path = source.getFile().getFullPathName();
        auto* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.toRawUTF8()]];
        auto* pdf = [[PDFDocument alloc] initWithURL:url];
        if (!pdf)
            return Result::fail("Could not open the score for printing.");
        NSPrintInfo* info = [[NSPrintInfo sharedPrintInfo] copy];
        const auto paper = document.pages().front().paper;
        [info setOrientation:paper.x > paper.y ? NSPaperOrientationLandscape : NSPaperOrientationPortrait];
        [info setPaperSize:NSMakeSize(paper.x, paper.y)];
        const bool interactive = savedPDF == File{};
        if (!interactive) {
            const auto destination = savedPDF.getFullPathName();
            [info setJobDisposition:NSPrintSaveJob];
            [info.dictionary setObject:[NSURL fileURLWithPath:[NSString stringWithUTF8String:destination.toRawUTF8()]]
                                 forKey:NSPrintJobSavingURL];
        }
        auto* job = [pdf printOperationForPrintInfo:info scalingMode:kPDFPrintPageScaleDownToFit autoRotate:YES];
        if (!job)
            return Result::fail("Could not open the print dialog.");
        [job setJobTitle:[NSString stringWithUTF8String:document.title.toRawUTF8()]];
        [job setShowsPrintPanel:interactive];
        [job setShowsProgressPanel:interactive];
        if (![job runOperation] && !interactive)
            return Result::fail("macOS could not save the print job.");
    }
    return Result::ok();
}
} // namespace

Result ScoreDocument::print(juce::Component&) const { return runPrint(*this, {}); }

#if SESSION_DAW_TESTS
Result ScoreDocument::verifyMacPrint(const File& target) const { return runPrint(*this, target); }
#endif

} // namespace daw
