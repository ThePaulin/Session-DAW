#include "ScorePrint.h"
#include "DesignTokens.h"
#include "Project.h"

#include <algorithm>

namespace daw {
using namespace juce;

ScoreDocument::ScoreDocument(Session source, String name, ScoreOutput mode, Id part)
    : title(std::move(name)), cue(std::move(source)), timing(cue), engraving(cue, timing), sheets(engraving.paginate(mode, part)) {}

String scorePdfFilename(const String& name)
{
    auto stem = name.replace(String::fromUTF8("♭"), "b").replace(String::fromUTF8("♯"), " sharp")
        .retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_").trim();
    return File::createLegalFileName(stem.isEmpty() ? "Score" : stem) + ".pdf";
}

String ScoreDocument::pdfTitle() const
{
    StringArray labels;
    if (!cue.score.cueId.empty())
        labels.add(asText(cue.score.cueId));
    labels.add(title);
    if (!sheets.empty()) {
        const auto part = sheets.front().part;
        const bool packet = part && sheets.size() > static_cast<std::size_t>(sheets.front().total);
        labels.add(packet ? "All parts" : engraving.heading(part));
    }
    return labels.joinIntoString(" / ");
}

String ScoreDocument::pdfSubject() const
{
    StringArray labels;
    if (!cue.score.credit.empty()) labels.add(asText(cue.score.credit));
    if (!cue.score.edition.empty()) labels.add(asText(cue.score.edition));
    Id previous = 0;
    for (const auto& sheet : sheets)
        if (sheet.part && sheet.part != previous) {
            labels.add(engraving.heading(sheet.part));
            previous = sheet.part;
        }
    return labels.joinIntoString(" / ");
}

String ScoreDocument::pdfFilename() const { return scorePdfFilename(pdfTitle().replace(" / ", " - ")); }

String ScoreDocument::describe(std::size_t index) const
{
    const auto& page = sheets.at(index);
    const auto& systems = page.systems;
    auto text = engraving.heading(page.part);
    if (!systems.empty())
        text += " / Bars " + String(systems.front().bars.front().number) + "-"
            + String(systems.back().bars.back().number + systems.back().bars.back().count - 1);
    if (sheets.size() > static_cast<std::size_t>(page.total))
        text += " / Part page " + String(page.number) + " of " + String(page.total);
    return text;
}

void ScoreDocument::draw(Graphics& g, std::size_t page) const { engraving.drawPage(g, sheets.at(page), title); }

Image ScoreDocument::render(std::size_t index, float scale) const
{
    const auto size = sheets.at(index).paper;
    Image image(Image::RGB, roundToInt(size.x * scale), roundToInt(size.y * scale), true);
    Graphics g(image);
    g.addTransform(AffineTransform::scale(scale));
    draw(g, index);
    return image;
}

#if !JUCE_MAC
Result ScoreDocument::writePDF(const File& target) const
{
    if (sheets.empty())
        return Result::fail("Select an individual part before exporting.");
    TemporaryFile temporary(target);
    {
        FileOutputStream stream(temporary.getFile());
        if (!stream.openedOk())
            return stream.getStatus();
        stream << "%PDF-1.4\n";
        std::vector<int64> offsets{0};
        auto begin = [&] {
            offsets.push_back(stream.getPosition());
            stream << static_cast<int>(offsets.size() - 1) << " 0 obj\n";
        };
        const auto count = static_cast<int>(sheets.size());
        begin();
        stream << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
        begin();
        stream << "<< /Type /Pages /Count " << count << " /Kids [ ";
        for (int i = 0; i < count; ++i)
            stream << 3 + 3 * i << " 0 R ";
        stream << "] >>\nendobj\n";
        for (int i = 0; i < count; ++i) {
            const auto& paper = sheets[static_cast<std::size_t>(i)].paper;
            const auto image = render(static_cast<std::size_t>(i), 3);
            MemoryOutputStream data;
            GZIPCompressorOutputStream compression(data, 5, 15);
            const Image::BitmapData pixels(image, Image::BitmapData::readOnly);
            std::vector<uint8> row(static_cast<std::size_t>(image.getWidth()));
            for (int y = 0; y < image.getHeight(); ++y) {
                for (int x = 0; x < image.getWidth(); ++x)
                    row[static_cast<std::size_t>(x)] = pixels.getPixelColour(x, y).getRed();
                if (!compression.write(row.data(), row.size()))
                    return Result::fail("Could not encode a score page.");
            }
            compression.flush();
            begin();
            stream << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << paper.x << " " << paper.y
                   << "] /Resources << /XObject << /Sheet " << 5 + 3 * i << " 0 R >> >> /Contents "
                   << 4 + 3 * i << " 0 R >>\nendobj\n";
            const auto content = "q\n" + String(paper.x) + " 0 0 " + String(paper.y) + " 0 0 cm\n/Sheet Do\nQ\n";
            begin();
            stream << "<< /Length " << static_cast<int64>(content.getNumBytesAsUTF8()) << " >>\nstream\n"
                   << content << "endstream\nendobj\n";
            begin();
            stream << "<< /Type /XObject /Subtype /Image /Width " << image.getWidth() << " /Height " << image.getHeight()
                   << " /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /Length "
                   << static_cast<int64>(data.getDataSize())
                   << " >>\nstream\n";
            if (!stream.write(data.getData(), data.getDataSize()))
                return Result::fail("Could not write a score page.");
            stream << "\nendstream\nendobj\n";
        }
        const auto utf16Hex = [](const String& text) {
            String hex("<FEFF");
            for (auto unit = text.toUTF16().getAddress(); *unit; ++unit)
                hex += String::toHexString(static_cast<int>(*unit)).paddedLeft('0', 4);
            return hex + ">";
        };
        const auto infoObject = static_cast<int>(offsets.size());
        begin();
        stream << "<< /Title " << utf16Hex(pdfTitle()) << " /Subject " << utf16Hex(pdfSubject()) << " >>\nendobj\n";
        const auto index = stream.getPosition();
        const auto entries = static_cast<int>(offsets.size());
        stream << "xref\n0 " << entries << "\n0000000000 65535 f \n";
        for (auto i = 1; i < entries; ++i)
            stream << String(offsets[static_cast<std::size_t>(i)]).paddedLeft('0', 10) << " 00000 n \n";
        stream << "trailer\n<< /Size " << entries << " /Root 1 0 R /Info " << infoObject
               << " 0 R >>\nstartxref\n" << index << "\n%%EOF\n";
        stream.flush();
        if (stream.getStatus().failed())
            return stream.getStatus();
    }
    return temporary.overwriteTargetFileWithTemporary() ? Result::ok() : Result::fail("Could not save the score PDF.");
}
#endif

#if !JUCE_MAC && !JUCE_WINDOWS
Result ScoreDocument::print(Component&) const { return Result::fail("Native printing is available on macOS and Windows."); }
#endif

class ScorePreview::Panel final : public Component {
public:
    explicit Panel(ScorePreview& parent) : owner(parent)
    {
        addAndMakeVisible(viewport);
        viewport.setViewedComponent(&paper, false);
        viewport.setScrollBarThickness(10);
        for (auto* button : {&previous, &next, &size, &go, &save, &print})
            addAndMakeVisible(*button);
        addAndMakeVisible(caption);
        caption.setFont(ui::font(12));
        caption.setColour(Label::textColourId, ui::ink);
        previous.onClick = [this] { owner.showPage(index - 1); };
        next.onClick = [this] { owner.showPage(index + 1); };
        size.onClick = [this] {
            zoomed = !zoomed;
            size.setButtonText(zoomed ? "Fit" : "Actual Size");
            updateSize();
        };
        go.onClick = [this] {
            const auto& sheet = owner.document->pages()[index];
            if (owner.locate && !sheet.systems.empty())
                owner.locate(sheet.part, sheet.systems.front().bars.front().start);
        };
        save.onClick = [this] { if (owner.savePDF) owner.savePDF(); };
        print.onClick = [this] { if (owner.print) owner.print(*owner.document); };
        setSize(850, 720);
        show(0);
    }

    void show(std::size_t page)
    {
        if (page >= owner.document->pages().size())
            return;
        index = page;
        const auto& doc = *owner.document;
        caption.setText(String(static_cast<int>(index + 1)) + " / " + String(static_cast<int>(doc.pages().size()))
                        + "   " + doc.describe(index), dontSendNotification);
        previous.setEnabled(index > 0);
        next.setEnabled(index + 1 < doc.pages().size());
        go.setEnabled(!doc.pages()[index].systems.empty());
        paper.image = doc.render(index, 1.4f);
        viewport.setViewPosition(0, 0);
        updateSize();
        paper.repaint();
    }

    void paint(Graphics& g) override { g.fillAll(ui::background); }
    void resized() override
    {
        auto bounds = getLocalBounds().reduced(8);
        auto row = bounds.removeFromTop(27);
        previous.setBounds(row.removeFromLeft(28));
        row.removeFromLeft(4);
        next.setBounds(row.removeFromLeft(28));
        print.setBounds(row.removeFromRight(60));
        row.removeFromRight(4);
        save.setBounds(row.removeFromRight(76));
        row.removeFromRight(4);
        go.setBounds(row.removeFromRight(95));
        row.removeFromRight(4);
        size.setBounds(row.removeFromRight(90));
        caption.setBounds(row.reduced(8, 0));
        viewport.setBounds(bounds.withTrimmedTop(8));
        updateSize();
    }

    std::size_t index{};

private:
    void updateSize()
    {
        if (owner.document->pages().empty())
            return;
        const auto dimensions = owner.document->pages()[index].paper;
        const auto scale = zoomed ? 1.0f : std::min(1.0f, std::min(
            static_cast<float>(viewport.getWidth() - 20) / dimensions.x,
            static_cast<float>(viewport.getHeight() - 20) / dimensions.y));
        auto width = roundToInt(dimensions.x * std::max(0.05f, scale));
        auto height = roundToInt(dimensions.y * std::max(0.05f, scale));
        paper.bounds = Rectangle<int>(width, height).withCentre({std::max(width + 12, viewport.getWidth() - 10) / 2,
                                                                  std::max(height + 12, viewport.getHeight() - 10) / 2});
        paper.setSize(std::max(width + 12, viewport.getWidth() - 10), std::max(height + 12, viewport.getHeight() - 10));
        paper.repaint();
    }

    struct Paper final : Component {
        void paint(Graphics& g) override
        {
            g.setColour(ui::line);
            g.drawRect(bounds.expanded(1));
            if (image.isValid())
                g.drawImage(image, bounds.toFloat());
        }
        Rectangle<int> bounds;
        Image image;
    } paper;
    ScorePreview& owner;
    Viewport viewport;
    Label caption;
    TextButton previous{"<"}, next{">"}, size{"Actual Size"}, go{"Go to Score"}, save{"Save PDF..."}, print{"Print..."};
    bool zoomed{};
};

ScorePreview::ScorePreview(std::shared_ptr<const ScoreDocument> doc, Component& parent)
    : DocumentWindow("Print Preview", ui::panel, DocumentWindow::closeButton), document(std::move(doc))
{
    setLookAndFeel(&parent.getLookAndFeel());
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    setResizeLimits(650, 450, 2000, 1500);
    setContentOwned(new Panel(*this), true);
    const auto available = Desktop::getInstance().getDisplays().getDisplayForRect(parent.getScreenBounds());
    const auto work = available ? available->userArea : Rectangle<int>(850, 720);
    centreAroundComponent(&parent, std::min(850, work.getWidth() - 30), std::min(740, work.getHeight() - 45));
}

void ScorePreview::closeButtonPressed() { setVisible(false); }
void ScorePreview::showPage(std::size_t index) { static_cast<Panel*>(getContentComponent())->show(index); }

#if SESSION_DAW_TESTS
Image ScorePreview::capturePage() const
{
    return getContentComponent()->createComponentSnapshot(getContentComponent()->getLocalBounds());
}
#endif

} // namespace daw
