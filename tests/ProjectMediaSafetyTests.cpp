#include <catch2/catch_test_macros.hpp>
#include "model/ProjectModel.h"
#include "../src/shared/core/SaveTarget.h"

using namespace dishsoap;

namespace
{
    struct MediaFixture
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("dishsoap-media-safety", {}, false);
        ~MediaFixture() { root.deleteRecursively(); }
    };
}

TEST_CASE ("Collected same-name same-size media remains distinct after relocation", "[app-safety]")
{
    MediaFixture fixture;
    const auto a = fixture.root.getChildFile ("a/take.wav");
    const auto b = fixture.root.getChildFile ("b/take.wav");
    REQUIRE (a.getParentDirectory().createDirectory());
    REQUIRE (b.getParentDirectory().createDirectory());
    REQUIRE (a.replaceWithText ("first audio"));
    REQUIRE (b.replaceWithText ("other audio"));
    REQUIRE (a.getSize() == b.getSize());
    const auto project = fixture.root.getChildFile ("Session/Session.dishsoap");
    REQUIRE (project.getParentDirectory().createDirectory());
    ProjectModel model;
    const auto first = model.addAudioSource (a), second = model.addAudioSource (b);
    // Independent source records may still reference the same original file.
    auto duplicate = model.getSourceById (first).createCopy();
    duplicate.setProperty (ids::id, ProjectModel::newId(), nullptr);
    model.sources().appendChild (duplicate, nullptr);
    juce::StringArray warnings;
    REQUIRE (model.saveTo (project, &warnings));
    CHECK (warnings.isEmpty());
    const juce::File collectedA (model.getSourceById (first)[ids::file].toString());
    const juce::File collectedB (model.getSourceById (second)[ids::file].toString());
    CHECK (collectedA != collectedB);
    CHECK (collectedA.loadFileAsString() == "first audio");
    CHECK (collectedB.loadFileAsString() == "other audio");
    CHECK (duplicate[ids::file].toString() == collectedA.getFullPathName());
    REQUIRE (model.saveTo (project, &warnings));
    CHECK (collectedA.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 2);
    const auto relocated = fixture.root.getChildFile ("Moved");
    REQUIRE (project.getParentDirectory().moveFileTo (relocated));
    REQUIRE (a.deleteFile());
    REQUIRE (b.deleteFile());
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (relocated.getChildFile (project.getFileName())));
    CHECK (juce::File (loaded.getSourceById (first)[ids::file].toString()).loadFileAsString() == "first audio");
    CHECK (juce::File (loaded.getSourceById (second)[ids::file].toString()).loadFileAsString() == "other audio");
}

TEST_CASE ("Collection reports missing and uncopied media without repointing", "[app-safety]")
{
    MediaFixture fixture;
    REQUIRE (fixture.root.createDirectory());
    const auto external = fixture.root.getChildFile ("take.wav");
    REQUIRE (external.replaceWithText ("original"));
    const auto project = fixture.root.getChildFile ("Session/Session.dishsoap");
    REQUIRE (project.getParentDirectory().createDirectory());
    // A file where the Audio directory should be is a portable failure fixture.
    REQUIRE (project.getSiblingFile ("Audio").replaceWithText ("do not replace"));
    ProjectModel model;
    const auto sourceId = model.addAudioSource (external);
    const auto missing = fixture.root.getChildFile ("missing.wav");
    model.addAudioSource (missing);
    juce::StringArray warnings;
    REQUIRE (model.saveTo (project, &warnings));
    CHECK (warnings.size() == 2);
    CHECK (warnings.contains (external.getFullPathName()));
    CHECK (warnings.contains (missing.getFullPathName()));
    CHECK (model.getSourceById (sourceId)[ids::file].toString() == external.getFullPathName());
    CHECK (project.getSiblingFile ("Audio").loadFileAsString() == "do not replace");
}

TEST_CASE ("Existing collection collisions include directories and earlier media", "[app-safety]")
{
    MediaFixture fixture;
    const auto project = fixture.root.getChildFile ("Session/Session.dishsoap");
    const auto collision = project.getSiblingFile ("Audio/take.wav");
    REQUIRE (collision.createDirectory());
    const auto source = fixture.root.getChildFile ("take.wav");
    REQUIRE (source.replaceWithText ("kept audio"));
    ProjectModel model;
    const auto id = model.addAudioSource (source);
    REQUIRE (model.saveTo (project));
    CHECK (collision.isDirectory());
    CHECK (juce::File (model.getSourceById (id)[ids::file].toString()).loadFileAsString() == "kept audio");
}

TEST_CASE ("Overwrite decisions inspect the normalized final save target", "[app-safety]")
{
    MediaFixture fixture;
    const auto chosen = fixture.root.getChildFile ("Song.dishsoap");
    const auto resolved = save_target::project (chosen);
    REQUIRE (resolved == fixture.root.getChildFile ("Song/Song.dishsoap"));
    REQUIRE (resolved.getParentDirectory().createDirectory());
    REQUIRE (resolved.replaceWithText ("existing project"));
    CHECK_FALSE (save_target::needsOverwriteConfirmation (chosen));
    CHECK (save_target::needsOverwriteConfirmation (resolved));
    CHECK (save_target::project (resolved) == resolved);
    CHECK (save_target::project (fixture.root.getChildFile ("Song/Song")) == resolved);
    const auto audio = fixture.root.getChildFile ("take.wav");
    REQUIRE (audio.replaceWithText ("existing audio"));
    CHECK (save_target::needsOverwriteConfirmation (save_target::audio (fixture.root.getChildFile ("take.txt"))));
    CHECK (save_target::audio (fixture.root.getChildFile ("take.aiff")).hasFileExtension ("aiff"));
    CHECK (save_target::audio ({}) == juce::File());
    CHECK (save_target::project ({}) == juce::File());
    CHECK (resolved.loadFileAsString() == "existing project");
    CHECK (audio.loadFileAsString() == "existing audio");
}
