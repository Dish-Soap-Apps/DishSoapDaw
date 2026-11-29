#include "dsp/VocalPitchAnalysis.h"
#include "dsp/VocalPitchRender.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

namespace
{
    using namespace dishsoap::dsp::vocal;

    struct Candidate
    {
        const char* id;
        const char* label;
        double pitchCenter;
        double drift;
        double modulation;
        double windowMs;
        double intervalMs;
    };

#if DISHSOAP_VOCAL_POLICY_COMPARISON
    constexpr std::array<Candidate, 6> candidates {{
        { "current", "Current strong (100 / 45 / 60%)",
          1.00, 0.45, 0.60, 32.0, 8.0 },
        { "detail", "Preserve detail (100 / 45 / 100%)",
          1.00, 0.45, 1.00, 32.0, 8.0 },
        { "balanced", "Balanced natural (100 / 65 / 85%)",
          1.00, 0.65, 0.85, 32.0, 8.0 },
        { "natural", "Preserve movement (100 / 80 / 100%)",
          1.00, 0.80, 1.00, 32.0, 8.0 },
        { "soft", "Soft center (80 / 80 / 100%)",
          0.80, 0.80, 1.00, 32.0, 8.0 },
        { "gentle", "Gentle center (65 / 100 / 100%)",
          0.65, 1.00, 1.00, 32.0, 8.0 }
    }};
    constexpr const char* featureName = "vocal-pitch-policy-comparison";
    constexpr const char* pageTitle = "Strong vocal correction-shape comparison";
    constexpr const char* pageLede = "The 32 / 8 ms backend, gain, smoothing, protection, and transitions are identical. Compare the source, then each correction shape. Pick the cleanest usable candidate for every technique; belt is the regression control.";
    constexpr const char* exportName = "vocal-pitch-policy-comparison.json";
#else
    constexpr std::array<Candidate, 5> candidates {{
        { "32-8", "32 / 8 ms (protocol 5)", 1.00, 0.45, 0.60, 32.0, 8.0 },
        { "64-16", "64 / 16 ms", 1.00, 0.45, 0.60, 64.0, 16.0 },
        { "80-20", "80 / 20 ms", 1.00, 0.45, 0.60, 80.0, 20.0 },
        { "96-24", "96 / 24 ms", 1.00, 0.45, 0.60, 96.0, 24.0 },
        { "120-30", "120 / 30 ms (protocol 6)", 1.00, 0.45, 0.60, 120.0, 30.0 }
    }};
    constexpr const char* featureName = "vocal-pitch-window-comparison";
    constexpr const char* pageTitle = "Strong vocal pitch window comparison";
    constexpr const char* pageLede = "Correction policy and level are identical. Compare the source, then each window. Pick the cleanest usable candidate for each technique; listen especially for chorus/phase smear, choppiness, and belt tearing.";
    constexpr const char* exportName = "vocal-pitch-window-comparison.json";
#endif

    constexpr std::array<const char*, 3> techniques {{
        "vibrato", "spoken", "belt"
    }};

    juce::File resolvePath (const juce::String& requested,
                            const juce::File& fallback)
    {
        if (requested.isEmpty()) return fallback;
        return juce::File::isAbsolutePath (requested) ? juce::File (requested)
            : juce::File::getCurrentWorkingDirectory().getChildFile (requested);
    }

    std::vector<NoteRenderEdit> makeStrongEdits (
        const Analysis& analysis, const Candidate& candidate)
    {
        std::vector<NoteRenderEdit> result;
        result.reserve (analysis.notes.size());
        for (const auto& note : analysis.notes)
        {
            NoteRenderEdit edit;
            edit.noteId = note.id;
            edit.useTarget = true;
            edit.targetMidi = std::round (note.centerMidi);
            edit.pitchCenter = (float) candidate.pitchCenter;
            edit.drift = (float) candidate.drift;
            edit.modulation = (float) candidate.modulation;
            edit.transition = 1.0f;
            result.push_back (edit);
        }
        return result;
    }


    bool writeMono (const juce::File& output,
                    const juce::AudioBuffer<float>& audio,
                    double sampleRate, float gain)
    {
        if (output.getParentDirectory().createDirectory().failed()
            || audio.getNumChannels() < 1 || audio.getNumSamples() <= 0)
            return false;
        juce::AudioBuffer<float> normalized (1, audio.getNumSamples());
        normalized.copyFrom (0, 0, audio, 0, 0, audio.getNumSamples());
        normalized.applyGain (gain);
        output.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (output.createOutputStream());
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream,
            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                .withNumChannels (1).withBitsPerSample (24));
        const bool written = writer != nullptr
            && writer->writeFromAudioSampleBuffer (
                normalized, 0, normalized.getNumSamples());
        writer.reset();
        stream.reset();
        return written;
    }

    juce::String htmlEscape (juce::String value)
    {
        return value.replace ("&", "&amp;").replace ("<", "&lt;")
            .replace (">", "&gt;").replace ("\"", "&quot;");
    }

    juce::String writeManifest (const juce::File& outputRoot)
    {
        juce::var manifest (new juce::DynamicObject());
        auto* root = manifest.getDynamicObject();
        root->setProperty ("schema", 1);
        root->setProperty ("feature", featureName);
#if DISHSOAP_VOCAL_POLICY_COMPARISON
        root->setProperty ("pitch_analysis_window_ms", 32.0);
        root->setProperty ("pitch_interval_ms", 8.0);
#else
        root->setProperty ("strong_center", 1.0);
        root->setProperty ("strong_drift", 0.45);
        root->setProperty ("strong_modulation", 0.60);
#endif
        root->setProperty ("strong_transition", 1.0);
        root->setProperty ("control_block_samples", 96);
        root->setProperty ("parameter_smoothing_ms", 22.0);
        root->setProperty ("protection_crossfade_ms", 10.0);

        juce::Array<juce::var> configurations;
        for (const auto& candidate : candidates)
        {
            juce::var item (new juce::DynamicObject());
            auto* object = item.getDynamicObject();
            object->setProperty ("id", candidate.id);
            object->setProperty ("label", candidate.label);
#if DISHSOAP_VOCAL_POLICY_COMPARISON
            object->setProperty ("center", candidate.pitchCenter);
            object->setProperty ("drift", candidate.drift);
            object->setProperty ("modulation", candidate.modulation);
#else
            object->setProperty ("window_ms", candidate.windowMs);
            object->setProperty ("interval_ms", candidate.intervalMs);
#endif
            configurations.add (std::move (item));
        }
        root->setProperty ("configurations", configurations);

        juce::Array<juce::var> files;
        for (const auto* technique : techniques)
        {
            const juce::String techniqueName (technique);
            const auto sourceName = techniqueName + "-source.wav";
            const auto sourceFile = outputRoot.getChildFile (sourceName);
            if (! sourceFile.existsAsFile()) return {};
            juce::var sourceEntry (new juce::DynamicObject());
            auto* sourceObject = sourceEntry.getDynamicObject();
            sourceObject->setProperty ("technique", techniqueName);
            sourceObject->setProperty ("role", "source");
            sourceObject->setProperty ("file", sourceName);
            sourceObject->setProperty ("bytes", sourceFile.getSize());
            sourceObject->setProperty (
                "sha256", juce::SHA256 (sourceFile).toHexString());
            files.add (std::move (sourceEntry));
            for (const auto& candidate : candidates)
            {
                const auto filename = techniqueName + "-" + candidate.id + ".wav";
                const auto file = outputRoot.getChildFile (filename);
                if (! file.existsAsFile()) return {};
                juce::var entry (new juce::DynamicObject());
                auto* object = entry.getDynamicObject();
                object->setProperty ("technique", techniqueName);
                object->setProperty ("role", "candidate");
                object->setProperty ("candidate", candidate.id);
                object->setProperty ("file", filename);
                object->setProperty ("bytes", file.getSize());
                object->setProperty ("sha256", juce::SHA256 (file).toHexString());
                files.add (std::move (entry));
            }
        }
        root->setProperty ("files", files);
        const auto canonical = juce::JSON::toString (manifest, false);
        const juce::SHA256 hash (
            canonical.toRawUTF8(), (size_t) canonical.getNumBytesAsUTF8());
        const auto sessionId = hash.toHexString();
        root->setProperty ("session_id", sessionId);
        if (! outputRoot.getChildFile ("session-manifest.json").replaceWithText (
                juce::JSON::toString (manifest, true)))
            return {};
        return sessionId;
    }

    bool writePage (const juce::File& outputRoot,
                    const juce::String& sessionId)
    {
        juce::String html = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Vocal pitch comparison</title><style>
:root{color-scheme:dark;--bg:#07131b;--panel:#102630;--line:#28505d;--ink:#eefcff;--muted:#a9c3cb;--cyan:#5ce1e6;--orange:#ffad5c}*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.45 system-ui,sans-serif}main{width:min(1200px,calc(100% - 2rem));margin:auto;padding:2rem 0 5rem}h1{color:var(--cyan)}.lede,.focus{color:var(--muted)}.card{background:var(--panel);border:1px solid var(--line);border-radius:16px;padding:1rem;margin:1rem 0}.players{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:.7rem}.player{background:#08171e;border-radius:10px;padding:.65rem}.player strong{display:block;min-height:2.8rem;color:var(--orange)}audio{width:100%}.choices{display:flex;flex-wrap:wrap;gap:.8rem;margin-top:1rem}label{display:flex;gap:.35rem}textarea{width:100%;min-height:4rem;margin-top:.8rem;background:#06141a;color:var(--ink);border:1px solid var(--line);border-radius:8px;padding:.6rem}button{margin:.8rem .5rem 0 0;border:1px solid var(--cyan);border-radius:999px;background:#12313b;color:var(--ink);padding:.65rem 1rem;font-weight:700}@media(max-width:800px){.players{grid-template-columns:1fr}}</style></head><body><main><h1>Strong vocal pitch window comparison</h1><p class="lede">Correction policy and level are identical. Compare the source, then each window. Pick the cleanest usable candidate for each technique; listen especially for chorus/phase smear, choppiness, and belt tearing.</p>)HTML";
        html = html.replace ("Strong vocal pitch window comparison", pageTitle)
            .replace ("Correction policy and level are identical. Compare the source, then each window. Pick the cleanest usable candidate for each technique; listen especially for chorus/phase smear, choppiness, and belt tearing.", pageLede);
        html += "<p class=\"focus\">Session <code>"
            + htmlEscape (sessionId.substring (0, 16)) + "</code></p>";
        for (const auto* technique : techniques)
        {
            const juce::String name (technique);
            html += "<section class=\"card\" data-technique=\"" + name
                + "\"><h2>" + name + "</h2><div class=\"players\"><div class=\"player\"><strong>Source</strong><audio controls preload=\"metadata\" src=\""
                + name + "-source.wav\"></audio></div>";
            for (const auto& candidate : candidates)
                html += "<div class=\"player\"><strong>" + htmlEscape (candidate.label)
                    + "</strong><audio controls preload=\"metadata\" src=\"" + name + "-"
                    + candidate.id + ".wav\"></audio></div>";
            html += "</div><div class=\"choices\">";
            for (const auto& candidate : candidates)
                html += "<label><input type=\"radio\" name=\"" + name
                    + "\" value=\"" + candidate.id + "\">" + htmlEscape (candidate.label)
                    + "</label>";
            html += "<label><input type=\"radio\" name=\"" + name
                + "\" value=\"none\">None acceptable</label></div><textarea aria-label=\""
                + name + " comments\" placeholder=\"What changed?\"></textarea></section>";
        }
        html += R"HTML(<button id="copy">Copy results JSON</button><button id="export">Export results JSON</button><p id="status" role="status"></p><script>
const sessionId=')HTML" + sessionId + "';const feature='" + featureName
            + "';const exportName='" + exportName + R"HTML(';const cards=[...document.querySelectorAll('.card')];document.querySelectorAll('audio').forEach(a=>a.addEventListener('play',()=>document.querySelectorAll('audio').forEach(b=>{if(b!==a)b.pause()})));function result(){const rows=cards.map(c=>({technique:c.dataset.technique,selected:c.querySelector('input:checked')?.value||'',comments:c.querySelector('textarea').value.trim()}));if(rows.some(r=>!r.selected)){document.getElementById('status').textContent='Choose one result for every technique.';return null}return JSON.stringify({schema:1,feature,sessionId,results:rows,completedAt:new Date().toISOString()},null,2)}document.getElementById('copy').onclick=async()=>{const text=result();if(!text)return;await navigator.clipboard.writeText(text);document.getElementById('status').textContent='Results copied.'};document.getElementById('export').onclick=()=>{const text=result();if(!text)return;const url=URL.createObjectURL(new Blob([text],{type:'application/json'}));const a=document.createElement('a');a.href=url;a.download=exportName;a.click();URL.revokeObjectURL(url);document.getElementById('status').textContent='Results exported.'};
</script></main></body></html>)HTML";
        return outputRoot.getChildFile ("index.html").replaceWithText (html);
    }
}

int main (int argc, char** argv)
{
    using namespace dishsoap::dsp::vocal;
    const auto fixtureRoot = resolvePath (argc > 1
        ? juce::String::fromUTF8 (argv[1]) : juce::String(),
        juce::File (DISHSOAP_VOCAL_FIXTURE_DIR));
    const auto outputRoot = resolvePath (argc > 2
        ? juce::String::fromUTF8 (argv[2]) : juce::String(),
        juce::File (DISHSOAP_VOCAL_COMPARE_DIR));
    if (outputRoot.createDirectory().failed()) return 2;
    const auto parsed = juce::JSON::parse (
        fixtureRoot.getChildFile ("manifest.json"));
    const auto* root = parsed.getDynamicObject();
    const auto* fixtures = root != nullptr
        ? root->getProperty ("technique_fixtures").getArray() : nullptr;
    if (fixtures == nullptr) return 2;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    int renderedTechniques = 0;
    for (const auto* requestedTechnique : techniques)
    {
        const juce::String technique (requestedTechnique);
        const juce::var* fixtureValue = nullptr;
        for (const auto& item : *fixtures)
            if (const auto* fixture = item.getDynamicObject();
                fixture != nullptr
                && fixture->getProperty ("technique").toString() == technique)
            {
                fixtureValue = &item;
                break;
            }
        const auto* fixture = fixtureValue != nullptr
            ? fixtureValue->getDynamicObject() : nullptr;
        if (fixture == nullptr) return 3;
        const auto inputFile = fixtureRoot.getChildFile (
            fixture->getProperty ("file").toString());
        std::unique_ptr<juce::AudioFormatReader> reader (
            formats.createReaderFor (inputFile));
        if (reader == nullptr || reader->lengthInSamples <= 0
            || reader->numChannels == 0)
            return 3;
        juce::AudioBuffer<float> decoded (
            (int) reader->numChannels, (int) reader->lengthInSamples);
        if (! reader->read (
                &decoded, 0, decoded.getNumSamples(), 0, true, true))
            return 3;
        juce::AudioBuffer<float> mono (1, decoded.getNumSamples());
        mono.clear();
        for (int channel = 0; channel < decoded.getNumChannels(); ++channel)
            mono.addFrom (0, 0, decoded, channel, 0,
                decoded.getNumSamples(), 1.0f / (float) decoded.getNumChannels());

        Options analysisOptions;
        analysisOptions.frameSize = 2048;
        analysisOptions.hopSize = 384;
        analysisOptions.minHz = 65.0f;
        analysisOptions.maxHz = 1100.0f;
        analysisOptions.clarityThreshold = 0.58f;
        analysisOptions.noteSplitSemitones = 0.85f;
        const auto analysis = analyse (
            mono.getReadPointer (0), mono.getNumSamples(),
            reader->sampleRate, analysisOptions);
        RenderPlanOptions planOptions;
        planOptions.automaticEditing = false;
        std::array<juce::AudioBuffer<float>, candidates.size()> rendered;
        float commonPeak = mono.getMagnitude (0, 0, mono.getNumSamples());
        for (size_t index = 0; index < candidates.size(); ++index)
        {
            RenderOptions renderOptions;
            renderOptions.controlBlockSamples = 96;
            renderOptions.parameterSmoothingMs = 22.0;
            renderOptions.protectionCrossfadeMs = 10.0;
            renderOptions.pitchAnalysisWindowMs = candidates[index].windowMs;
            renderOptions.pitchIntervalMs = candidates[index].intervalMs;
            auto result = renderNoteEdits (
                mono, reader->sampleRate, analysis,
                makeStrongEdits (analysis, candidates[index]),
                planOptions, renderOptions);
            if (! result.rendered)
            {
                std::cerr << "Rejected " << technique << ' '
                          << candidates[index].id
                          << ": invalidAnalysis=" << result.plan.invalidAnalysis
                          << ", invalidOptions=" << result.plan.invalidOptions
                          << ", invalidEdits=" << result.plan.invalidEdits
                          << ", invalidTimingMap=" << result.plan.invalidTimingMap
                          << ", invalidRenderOptions=" << result.invalidRenderOptions
                          << '\n';
                return 4;
            }
            rendered[index] = std::move (result.audio);
            commonPeak = std::max (commonPeak, rendered[index].getMagnitude (
                0, 0, rendered[index].getNumSamples()));
        }
        const float gain = juce::Decibels::decibelsToGain (-2.0f)
            / std::max (commonPeak, 1.0e-6f);
        if (! writeMono (outputRoot.getChildFile (
                technique + "-source.wav"), mono, reader->sampleRate, gain))
            return 5;
        for (size_t index = 0; index < candidates.size(); ++index)
            if (! writeMono (outputRoot.getChildFile (
                    technique + "-" + candidates[index].id + ".wav"),
                    rendered[index], reader->sampleRate, gain))
                return 5;
        ++renderedTechniques;
    }

    const auto sessionId = writeManifest (outputRoot);
    if (sessionId.isEmpty() || ! writePage (outputRoot, sessionId))
        return 6;
    std::cout << "Rendered " << renderedTechniques << " techniques to "
              << outputRoot.getFullPathName() << "\nSession ID: "
              << sessionId << '\n';
    return renderedTechniques == (int) techniques.size() ? 0 : 7;
}
