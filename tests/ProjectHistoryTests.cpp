#include <catch2/catch_test_macros.hpp>
#include "io/ProjectBackups.h"
#include "io/ProjectVersions.h"
#include "model/ProjectModel.h"

using namespace dishsoap;

namespace
{
    struct HistoryFixture
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("dishsoap-history-safety", {}, false);
        ProjectModel model;
        juce::File project (const juce::String& name)
        {
            REQUIRE (root.createDirectory());
            const auto file = root.getChildFile (name + ".dishsoap");
            REQUIRE (model.saveTo (file));
            return file;
        }
        ~HistoryFixture() { root.deleteRecursively(); }
    };
}

TEST_CASE ("Backup retention isolates projects sharing a folder", "[app-safety][project-history]")
{
    HistoryFixture f;
    const auto alpha = f.project ("Alpha"), zeta = f.project ("Zeta"), similar = f.project ("Alpha remix");
    const auto time = juce::Time (2026, 8, 5, 10, 0, 0);
    const auto a = project_backups::create (alpha, time, 1);
    const auto z = project_backups::create (zeta, time, 1);
    const auto s = project_backups::create (similar, time, 1);
    REQUIRE (a.existsAsFile()); REQUIRE (z.existsAsFile()); REQUIRE (s.existsAsFile());
    const auto unknown = project_backups::folderFor (alpha).getChildFile ("unowned.dishsoap");
    REQUIRE (unknown.replaceWithText ("<Project/>"));
    const auto malformed = unknown.getSiblingFile ("malformed.dishsoap");
    REQUIRE (malformed.replaceWithText ("not xml"));
    const auto latest = project_backups::create (alpha, time + juce::RelativeTime::seconds (1), 1);
    REQUIRE (latest.existsAsFile());
    CHECK_FALSE (a.existsAsFile());
    CHECK (z.existsAsFile()); CHECK (s.existsAsFile());
    CHECK (unknown.existsAsFile()); CHECK (malformed.existsAsFile());
    CHECK (project_backups::originalProjectFor (latest) == alpha);
}

TEST_CASE ("Same-second backups retain the newest generations and survive clock rollback", "[app-safety][project-history]")
{
    HistoryFixture f;
    const auto project = f.project ("Session");
    const auto time = juce::Time (2026, 8, 5, 10, 0, 0);
    std::vector<juce::File> copies;
    for (int i = 0; i < 13; ++i)
    {
        copies.push_back (project_backups::create (project, time, 20));
        REQUIRE (copies.back().existsAsFile());
    }
    const auto newest = project_backups::create (project, time, 2);
    CHECK (newest.existsAsFile());
    CHECK (copies.back().existsAsFile());
    for (size_t i = 0; i + 1 < copies.size(); ++i) CHECK_FALSE (copies[i].existsAsFile());
    const auto rollback = project_backups::create (project, time - juce::RelativeTime::days (1), 1);
    CHECK (rollback.existsAsFile());
    CHECK_FALSE (newest.existsAsFile());
    CHECK_FALSE (copies.back().existsAsFile());
}

TEST_CASE ("Named versions list only their owner and sort by creation not label or suffix", "[app-safety][project-history]")
{
    HistoryFixture f;
    const auto alpha = f.project ("Alpha"), similar = f.project ("Alpha alternate");
    const auto time = juce::Time (2026, 8, 5, 10, 0, 0);
    const auto foreign = project_versions::create (similar, f.model.state, "Foreign", time);
    REQUIRE (foreign.existsAsFile());
    std::vector<juce::File> versions;
    for (int i = 0; i < 13; ++i)
    {
        versions.push_back (project_versions::create (alpha, f.model.state, i % 2 ? "A" : "Z", time));
        REQUIRE (versions.back().existsAsFile());
    }
    const auto listed = project_versions::list (alpha);
    REQUIRE (listed.size() == 13);
    for (int i = 0; i < listed.size(); ++i) CHECK (listed[i] == versions[versions.size() - 1 - (size_t) i]);
    CHECK (project_versions::list (similar).size() == 1);
}

TEST_CASE ("Legacy version timestamps survive relocation and restore strips new history metadata", "[app-safety][project-history]")
{
    HistoryFixture f;
    const auto project = f.project ("Legacy");
    const auto time = juce::Time (2026, 8, 5, 10, 0, 0);
    const auto old = project_versions::create (project, f.model.state, "Z older", time);
    const auto current = project_versions::create (project, f.model.state, "A newer", time + juce::RelativeTime::days (1));
    auto legacy = juce::XmlDocument::parse (old);
    REQUIRE (legacy != nullptr);
    legacy->removeAttribute (project_history::createdAttribute);
    legacy->removeAttribute (project_history::sequenceAttribute);
    REQUIRE (legacy->writeTo (old));
    REQUIRE (old.setLastModificationTime (time + juce::RelativeTime::days (10)));
    const auto list = project_versions::list (project);
    REQUIRE (list.size() == 2);
    CHECK (list[0] == current);
    ProjectModel restored;
    REQUIRE (restored.loadFrom (current));
    CHECK_FALSE (restored.state.hasProperty (project_history::createdAttribute));
    CHECK_FALSE (restored.state.hasProperty (project_history::sequenceAttribute));
    const auto relocated = f.root.getSiblingFile (f.root.getFileName() + "-moved");
    REQUIRE (f.root.moveFileTo (relocated));
    f.root = relocated;
    const auto movedProject = relocated.getChildFile (project.getFileName());
    const auto movedList = project_versions::list (movedProject);
    REQUIRE (movedList.size() == 2);
    CHECK (project_backups::originalProjectFor (movedList[0]) == movedProject);
}

TEST_CASE ("Invalid project input cannot prune valid backup history", "[app-safety][project-history]")
{
    HistoryFixture f;
    const auto project = f.project ("Session");
    const auto backup = project_backups::create (project);
    REQUIRE (backup.existsAsFile());
    REQUIRE (project.replaceWithText ("<NotAProject/>"));
    CHECK (project_backups::create (project, juce::Time::getCurrentTime(), 1) == juce::File());
    CHECK (backup.existsAsFile());
}
