#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// Asks GitHub for the latest SMPL-CLIP release and compares it with this build's version.
// Runs on a background thread and reports back on the message thread. It only reads the
// public release list: nothing is downloaded or installed; "Download" opens the release page.
class UpdateChecker
{
public:
    enum class State { idle, checking, upToDate, available, failed };

    static constexpr const char* releasesApi  = "https://api.github.com/repos/styrant/SMPL-CLIP/releases/latest";
    static constexpr const char* releasesPage = "https://github.com/styrant/SMPL-CLIP/releases/latest";

    State state = State::idle;
    juce::String latestVersion, pageUrl { releasesPage }, error;
    std::function<void()> onChange;

    static juce::String currentVersion() { return JucePlugin_VersionString; }

    // "0.1.10" > "0.1.9": compare each number, not the text
    static int compare (const juce::String& a, const juce::String& b)
    {
        auto pa = juce::StringArray::fromTokens (a.trimCharactersAtStart ("vV"), ".", {});
        auto pb = juce::StringArray::fromTokens (b.trimCharactersAtStart ("vV"), ".", {});
        for (int i = 0; i < juce::jmax (pa.size(), pb.size()); ++i)
        {
            const int x = pa[i].getIntValue(), y = pb[i].getIntValue();
            if (x != y) return x < y ? -1 : 1;
        }
        return 0;
    }

    void check()
    {
        if (state == State::checking) return;
        state = State::checking; error = {}; notify();
        auto alive = token;
        juce::Thread::launch ([this, alive]
        {
            juce::String tag, page, err;
            int status = 0;
            auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                            .withConnectionTimeoutMs (8000)
                            .withStatusCode (&status)
                            .withExtraHeaders ("Accept: application/vnd.github+json\r\nUser-Agent: SMPL-CLIP-update-check");
            if (auto stream = juce::URL (releasesApi).createInputStream (opts))
            {
                const auto json = juce::JSON::parse (stream->readEntireStreamAsString());
                tag  = json.getProperty ("tag_name", {}).toString().trimCharactersAtStart ("vV");
                page = json.getProperty ("html_url", releasesPage).toString();
                if (status != 200 || tag.isEmpty()) err = "GitHub answered " + juce::String (status);
            }
            else err = "No connection to GitHub";

            juce::MessageManager::callAsync ([this, alive, tag, page, err]
            {
                if (! *alive) return;   // the editor was closed while checking
                if (err.isNotEmpty()) { state = State::failed; error = err; }
                else { latestVersion = tag; pageUrl = page; state = compare (currentVersion(), tag) < 0 ? State::available : State::upToDate; }
                notify();
            });
        });
    }

    void openReleasePage() const { juce::URL (pageUrl).launchInDefaultBrowser(); }

    juce::String statusText() const
    {
        switch (state)
        {
            case State::checking:  return "Checking GitHub...";
            case State::upToDate:  return "Up to date (latest is " + latestVersion + ")";
            case State::available: return "Version " + latestVersion + " is available";
            case State::failed:    return "Could not check: " + error;
            default:               return "Not checked yet";
        }
    }

    ~UpdateChecker() { *token = false; }

private:
    std::shared_ptr<bool> token = std::make_shared<bool> (true);
    void notify() { if (onChange) onChange(); }
};
