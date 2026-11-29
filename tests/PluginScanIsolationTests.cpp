#include <catch2/catch_test_macros.hpp>

#include "hosting/PluginScanIsolation.h"

using namespace dishsoap;

namespace
{
    constexpr const char* formatName = "Test Format";
    constexpr const char* identifier = "/tmp/dishsoap-isolation-test.plugin";
}

TEST_CASE ("Plugin scan protocol validates descriptions before adoption")
{
    juce::OwnedArray<juce::PluginDescription> source;
    auto description = std::make_unique<juce::PluginDescription>();
    description->name = "Protocol Test";
    description->pluginFormatName = formatName;
    description->fileOrIdentifier = identifier;
    source.add (description.release());
    const auto response = plugin_scan::makeResponse (source)->toString();

    juce::OwnedArray<juce::PluginDescription> parsed;
    CHECK (plugin_scan::parseResponse (response, formatName, identifier, parsed).wasOk());
    REQUIRE (parsed.size() == 1);
    CHECK (parsed[0]->name == "Protocol Test");

    juce::OwnedArray<juce::PluginDescription> wrongFormat;
    CHECK (plugin_scan::parseResponse (response, "Wrong Format", identifier, wrongFormat).failed());
    CHECK (wrongFormat.isEmpty());
    juce::OwnedArray<juce::PluginDescription> wrongModule;
    CHECK (plugin_scan::parseResponse (response, formatName, "/tmp/other.plugin", wrongModule).failed());
    CHECK (wrongModule.isEmpty());
}

TEST_CASE ("Plugin scanner helper is a real isolated process with bounded failure")
{
    const juce::File helper (DISHSOAP_SCANNER_TEST_PATH);
    REQUIRE (helper.existsAsFile());

    const auto success = plugin_scan::runHelper (helper, formatName, identifier, 2000, {}, "success");
    REQUIRE (success.succeeded());
    juce::OwnedArray<juce::PluginDescription> found;
    REQUIRE (plugin_scan::parseResponse (success.responseXml, formatName, identifier, found).wasOk());
    REQUIRE (found.size() == 1);
    CHECK (found[0]->name == "Isolation Test Plugin");

    const auto failed = plugin_scan::runHelper (helper, formatName, identifier, 2000, {}, "fail");
    CHECK (failed.launched);
    CHECK_FALSE (failed.succeeded());
    CHECK (failed.exitCode == 86);

    const auto started = juce::Time::getMillisecondCounterHiRes();
    const auto timedOut = plugin_scan::runHelper (helper, formatName, identifier, 120, {}, "hang");
    const auto elapsed = juce::Time::getMillisecondCounterHiRes() - started;
    CHECK (timedOut.launched);
    CHECK (timedOut.timedOut);
    CHECK_FALSE (timedOut.succeeded());
    CHECK (elapsed < 1500.0);
}

TEST_CASE ("Plugin scanner helper discovers a real CLAP module in isolation")
{
    const juce::File helper (DISHSOAP_SCANNER_TEST_PATH);
    const juce::File module (DISHSOAP_TEST_CLAP_PATH);
    REQUIRE (helper.existsAsFile());
    REQUIRE (module.existsAsFile());

    const auto result = plugin_scan::runHelper (
        helper, "CLAP", module.getFullPathName(), 5000);
    INFO (result.responseXml);
    REQUIRE (result.succeeded());

    juce::OwnedArray<juce::PluginDescription> found;
    const auto parsed = plugin_scan::parseResponse (
        result.responseXml, "CLAP", module.getFullPathName(), found);
    INFO (parsed.getErrorMessage());
    REQUIRE (parsed.wasOk());
    REQUIRE (found.size() == 1);
    CHECK (found[0]->name == "Dish Soap Test CLAP Gain");
    CHECK (found[0]->manufacturerName == "Dish Soap Tests");
    CHECK (found[0]->numInputChannels == 2);
    CHECK (found[0]->numOutputChannels == 2);
}

TEST_CASE ("Plugin scanner cancellation terminates a pending probe")
{
    const juce::File helper (DISHSOAP_SCANNER_TEST_PATH);
    int polls = 0;
    const auto cancelled = plugin_scan::runHelper (
        helper, formatName, identifier, 2000, [&polls] { return ++polls > 2; }, "hang");
    CHECK (cancelled.launched);
    CHECK (cancelled.cancelled);
    CHECK_FALSE (cancelled.succeeded());
}
