#pragma once

#include "Session.h"
#include <juce_core/juce_core.h>

namespace daw {

juce::String asText(const std::string& text);

enum class DocumentKind { project, orchestra };
juce::Result writeDocument(const juce::File& file, const Session& session, DocumentKind kind);
juce::Result readDocument(const juce::File& file, Session& destination, DocumentKind kind);

enum class ResourceStatus { unassigned, missing, located };
bool isAbsoluteResourcePath(const juce::String& path);
juce::File localResourceFile(const Resource& resource);
ResourceStatus resourceStatus(const Resource& resource);

struct TemplateChoice {
    juce::String name;
    juce::File file; // The in-app factory template has no backing file.
    bool isFactory() const { return file == juce::File{}; }
};

class TemplateLibrary {
public:
    explicit TemplateLibrary(juce::File appData);
    static juce::File defaultAppData();
    juce::File folder() const;
    std::vector<TemplateChoice> choices() const;
    juce::Result newSession(const TemplateChoice&, Session&) const;
    juce::Result save(const juce::File&, const Session&) const;
    TemplateChoice defaultChoice() const;
    juce::Result setDefault(const TemplateChoice&) const;

private:
    juce::File root;
};

} // namespace daw
