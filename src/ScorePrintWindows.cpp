#include "ScorePrint.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>

namespace daw {
using namespace juce;

namespace {
Result runPrint(const ScoreDocument& document, HDC dc, const File& target)
{
    DOCINFOW info{};
    info.cbSize = sizeof(info);
    info.lpszDocName = document.title.toWideCharPointer();
    const auto destination = target.getFullPathName();
    if (target != File{})
        info.lpszOutput = destination.toWideCharPointer();
    if (StartDocW(dc, &info) <= 0)
        return Result::fail("The printer could not start the score job.");
    const int width = GetDeviceCaps(dc, HORZRES);
    const int height = GetDeviceCaps(dc, VERTRES);
    for (std::size_t index = 0; index < document.pages().size(); ++index) {
        const auto image = document.render(index, 3);
        const bool rotate = (width > height) != (image.getWidth() > image.getHeight());
        const auto w = rotate ? image.getHeight() : image.getWidth();
        const auto h = rotate ? image.getWidth() : image.getHeight();
        // A top-down BGRA DIB avoids row padding and keeps GDI's origin at the
        // top of the image, just like the score renderer.
        Image dib(Image::ARGB, w, h, true, SoftwareImageType{});
        Graphics g(dib);
        if (rotate)
            g.drawImageTransformed(image, AffineTransform::rotation(MathConstants<float>::halfPi).translated(static_cast<float>(w), 0));
        else
            g.drawImageAt(image, 0, 0);
        Image::BitmapData pixels(dib, Image::BitmapData::readOnly);
        BITMAPINFO bitmap{};
        bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = w;
        bitmap.bmiHeader.biHeight = -h;
        bitmap.bmiHeader.biPlanes = 1;
        bitmap.bmiHeader.biBitCount = 32;
        bitmap.bmiHeader.biCompression = BI_RGB;
        if (StartPage(dc) <= 0) {
            AbortDoc(dc);
            return Result::fail("The printer could not start a score page.");
        }
        SetStretchBltMode(dc, HALFTONE);
        const auto scale = std::min(static_cast<double>(width) / w, static_cast<double>(height) / h);
        const auto dw = roundToInt(w * scale), dh = roundToInt(h * scale);
        const auto lines = StretchDIBits(dc, (width - dw) / 2, (height - dh) / 2, dw, dh,
                                        0, 0, w, h, pixels.data, &bitmap, DIB_RGB_COLORS, SRCCOPY);
        if (lines <= 0 || EndPage(dc) <= 0) {
            AbortDoc(dc);
            return Result::fail("The printer could not render a score page.");
        }
    }
    return EndDoc(dc) > 0 ? Result::ok() : Result::fail("The printer could not finish the score job.");
}
} // namespace

Result ScoreDocument::print(Component& parent) const
{
    if (pages().empty())
        return Result::fail("Select an individual part before printing.");

    struct Printer {
        PRINTDLGW dialog{};
        ~Printer()
        {
            if (dialog.hDC) DeleteDC(dialog.hDC);
            if (dialog.hDevMode) GlobalFree(dialog.hDevMode);
            if (dialog.hDevNames) GlobalFree(dialog.hDevNames);
        }
    } printer;
    auto& dialog = printer.dialog;
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = static_cast<HWND>(parent.getWindowHandle());
    dialog.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS | PD_USEDEVMODECOPIESANDCOLLATE;
    dialog.nCopies = 1;
    if (!PrintDlgW(&dialog))
        return CommDlgExtendedError() ? Result::fail("Could not open the Windows print dialog.") : Result::ok();
    return runPrint(*this, dialog.hDC, {});
}

#if SESSION_DAW_TESTS
Result ScoreDocument::verifyWindowsPrint(const File& target) const
{
    const auto dc = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
    if (!dc)
        return Result::fail("Microsoft Print to PDF is unavailable.");
    const auto result = runPrint(*this, dc, target);
    DeleteDC(dc);
    return result;
}
#endif

} // namespace daw
