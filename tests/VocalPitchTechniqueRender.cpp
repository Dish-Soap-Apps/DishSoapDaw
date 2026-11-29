#include "dsp/VocalPitchAnalysis.h"
#include "dsp/VocalPitchRender.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    using namespace dishsoap::dsp::vocal;

    juce::File resolvePath (const juce::String& requested, const juce::File& fallback)
    {
        if (requested.isEmpty()) return fallback;
        return juce::File::isAbsolutePath (requested) ? juce::File (requested)
            : juce::File::getCurrentWorkingDirectory().getChildFile (requested);
    }

    std::vector<NoteRenderEdit> makePitchEdits (const Analysis& analysis, bool strong)
    {
        std::vector<NoteRenderEdit> result;
        result.reserve (analysis.notes.size());
        for (const auto& note : analysis.notes)
        {
            NoteRenderEdit edit;
            edit.noteId = note.id;
            edit.useTarget = true;
            edit.targetMidi = std::round (note.centerMidi);
            edit.pitchCenter = strong ? 1.0f : 0.35f;
            const bool preserveVibrato = strong
                && pitchModulationProfile (note).isVibratoLike();
            edit.drift = strong
                ? (preserveVibrato ? 0.45f : 0.65f) : 0.90f;
            edit.modulation = strong
                ? (preserveVibrato ? 1.0f : 0.85f) : 1.0f;
            edit.transition = strong ? 1.0f : 0.5f;
            result.push_back (edit);
        }
        return result;
    }

    RenderOptions listeningRenderOptions()
    {
        RenderOptions options;
        options.controlBlockSamples = 96;
        options.parameterSmoothingMs = 22.0;
        options.protectionCrossfadeMs = 10.0;
        options.pitchAnalysisWindowMs = 32.0;
        options.pitchIntervalMs = 8.0;
        return options;
    }

    bool writeComparison (const juce::File& output,
                          const juce::AudioBuffer<float>& source,
                          const juce::AudioBuffer<float>& corrected,
                          double sampleRate, float gain)
    {
        if (output.getParentDirectory().createDirectory().failed()) return false;
        const int samples = source.getNumSamples();
        juce::AudioBuffer<float> comparison (2, samples);
        comparison.copyFrom (0, 0, source, 0, 0, samples);
        comparison.copyFrom (1, 0, corrected, 0, 0, samples);
        comparison.applyGain (gain);
        output.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (output.createOutputStream());
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream,
            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                .withNumChannels (2).withBitsPerSample (24));
        const bool written = writer != nullptr
            && writer->writeFromAudioSampleBuffer (comparison, 0, samples);
        writer.reset();
        stream.reset();
        return written;
    }

    bool writeMono (const juce::File& output, const juce::AudioBuffer<float>& audio,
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

    struct ListeningItem
    {
        juce::String technique;
        juce::String safety;
        juce::String focus;
        int vibratoLikeNotes = 0;
    };

    struct TimingItem
    {
        juce::String id;
        juce::String technique;
        juce::String safety;
        juce::String label;
        juce::String focus;
        juce::String editSummary;
    };

    struct TimingSpec
    {
        juce::String id;
        juce::String technique;
        juce::String label;
        juce::String focus;
        double offsetSeconds = 0.0;
        float scale = 1.0f;
    };

    struct TimingRender
    {
        TimingItem item;
        juce::AudioBuffer<float> audio;
    };

    std::optional<TimingRender> makeTimingRender (
        const TimingSpec& spec, const Analysis& analysis,
        const juce::AudioBuffer<float>& source, double sampleRate,
        RenderOptions renderOptions)
    {
        std::vector<const Note*> candidates;
        for (const auto& note : analysis.notes)
            if (note.startSeconds > 0.25
                && note.endSeconds < source.getNumSamples() / sampleRate - 0.25)
                candidates.push_back (&note);
        std::stable_sort (candidates.begin(), candidates.end(), [] (const auto* left,
                                                                     const auto* right)
        {
            return left->endSeconds - left->startSeconds
                > right->endSeconds - right->startSeconds;
        });
        for (const auto* note : candidates)
        {
            NoteRenderEdit edit;
            edit.noteId = note->id;
            edit.timingOffsetSeconds = spec.offsetSeconds;
            edit.timingScale = spec.scale;
            auto rendered = renderNoteEdits (
                source, sampleRate, analysis, { edit }, {}, renderOptions);
            if (! rendered.rendered || ! rendered.plan.hasTimingEdits)
                continue;
            TimingRender result;
            result.item = { spec.id, spec.technique, "suitable", spec.label, spec.focus,
                "Detected note " + juce::String (note->id)
                    + ", " + juce::String (note->startSeconds, 3) + "-"
                    + juce::String (note->endSeconds, 3) + " s; offset "
                    + juce::String (spec.offsetSeconds * 1000.0, 0) + " ms; length "
                    + juce::String (spec.scale, 2) + "x." };
            result.audio = std::move (rendered.audio);
            return result;
        }
        return std::nullopt;
    }

    juce::String listeningFocus (const juce::String& technique)
    {
        if (technique == "straight")
            return "Pitch centers settle without chorusing, phase smear, or vowel change.";
        if (technique == "vibrato")
            return "Conservative mode retains rate and depth; strong mode reduces depth without stepping or warble.";
        if (technique == "breathy")
            return "Air noise remains continuous and centered; the vowel does not become metallic.";
        if (technique == "vocal-fry")
            return "Safety stress only: pulses must not double, disappear, or become a robotic buzz.";
        if (technique == "belt")
            return "Dense harmonics and vowel identity remain intact without tearing at note changes.";
        return "Consonants remain dry and intelligible; unpitched words are not pulled into notes.";
    }

    juce::String htmlEscape (juce::String value)
    {
        return value.replace ("&", "&amp;").replace ("<", "&lt;")
            .replace (">", "&gt;").replace ("\"", "&quot;");
    }

    bool writeListeningPage (const juce::File& outputRoot,
                             const std::vector<ListeningItem>& items,
                             const std::vector<TimingItem>& timingItems,
                             const juce::String& sessionId)
    {
        juce::String html = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Dish Soap Vocal Pitch and Timing Listening Gate</title>
<style>
:root{color-scheme:dark;--bg:#07131b;--panel:#102630;--line:#28505d;--ink:#eefcff;--muted:#a9c3cb;--cyan:#5ce1e6;--orange:#ffad5c;--bad:#ff7d8f;--good:#78e6aa}
*{box-sizing:border-box}body{margin:0;background:radial-gradient(circle at 12% 4%,#16404c 0,transparent 30rem),var(--bg);color:var(--ink);font:16px/1.5 system-ui,sans-serif}
main{width:min(1100px,calc(100% - 2rem));margin:auto;padding:2rem 0 5rem}header{padding:1.4rem 0 1rem}h1{font-size:clamp(1.8rem,4vw,3rem);line-height:1.05;margin:.2rem 0;color:var(--cyan)}h2{margin:.1rem 0}.lede,.focus,.help{color:var(--muted)}.progress{position:sticky;top:0;z-index:5;background:#07131beF;border:1px solid var(--line);border-radius:999px;padding:.65rem 1rem;margin:1rem 0;backdrop-filter:blur(8px)}.card{background:linear-gradient(145deg,#112b36,#0c2029);border:1px solid var(--line);border-radius:18px;padding:1.2rem;margin:1rem 0;box-shadow:0 14px 35px #0005}.top{display:flex;gap:.8rem;align-items:center;justify-content:space-between}.badge{border:1px solid var(--cyan);border-radius:999px;padding:.2rem .65rem;color:var(--cyan);font-size:.82rem}.badge.unsuitable{border-color:var(--bad);color:var(--bad)}.players{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:.8rem;margin:1rem 0}.timing-card .players{grid-template-columns:repeat(2,minmax(0,1fr))}.player{background:#08171e;border-radius:12px;padding:.75rem}.player strong{display:block;margin-bottom:.45rem}audio{width:100%}.decisions{display:grid;grid-template-columns:1fr 1fr;gap:.8rem}fieldset{border:1px solid var(--line);border-radius:12px;padding:.75rem}legend{color:var(--orange);font-weight:700}label.choice{display:inline-flex;gap:.35rem;margin-right:.8rem}textarea{width:100%;min-height:5rem;margin-top:.8rem;border:1px solid var(--line);border-radius:10px;background:#06141a;color:var(--ink);padding:.7rem}.actions{display:flex;flex-wrap:wrap;gap:.7rem;margin-top:1.2rem}button{border:1px solid var(--cyan);border-radius:999px;background:#12313b;color:var(--ink);font-weight:700;padding:.7rem 1.1rem;cursor:pointer}button:hover,button:focus-visible{background:#1b4653;outline:3px solid #5ce1e655;outline-offset:2px}.primary{background:var(--cyan);color:#041216}.status{min-height:1.5rem;color:var(--orange);font-weight:700}.warning{border-left:4px solid var(--bad);padding:.6rem .8rem;background:#351923;color:#ffdce2}@media(max-width:760px){.players,.timing-card .players,.decisions{grid-template-columns:1fr}.top{align-items:flex-start;flex-direction:column}}
</style>
</head>
<body><main>
<header><p class="help">Professional validation session</p><h1>Vocal pitch and timing listening gate</h1><p class="lede">Use the same headphones or monitors throughout. Compare the source first, then each correction. Judge artifacts, timing integrity, and intelligibility&mdash;not whether you personally prefer tighter pitch or rhythm.</p></header>
<div class="progress" id="progress" role="status" aria-live="polite">0 decisions completed</div>
)HTML";
        html += "<p class=\"help\">Session <code>" + htmlEscape (sessionId.substring (0, 16))
            + "</code></p>";
        for (const auto& item : items)
        {
            const auto id = htmlEscape (item.technique);
            const bool blocked = item.safety != "suitable";
            html += "<section class=\"card\" data-technique=\"" + id + "\" data-safety=\""
                + htmlEscape (item.safety) + "\"><div class=\"top\"><h2>"
                + id.replace ("-", " ") + "</h2><span class=\"badge "
                + (blocked ? "unsuitable" : "") + "\">" + htmlEscape (item.safety)
                + "</span></div><p class=\"focus\">" + htmlEscape (item.focus) + "</p>";
            if (blocked)
                html += "<p class=\"warning\"><strong>Safety stress case:</strong> automatic editing is blocked. Evaluate the renderer only; this does not approve automatic note mapping.</p>";
            html += "<div class=\"players\"><div class=\"player\"><strong>Source</strong><audio controls preload=\"metadata\" src=\""
                + id + "-source.wav\"></audio></div><div class=\"player\"><strong>Conservative</strong><audio controls preload=\"metadata\" src=\""
                + id + "-conservative-mono.wav\"></audio></div><div class=\"player\"><strong>Strong</strong><audio controls preload=\"metadata\" src=\""
                + id + "-strong-mono.wav\"></audio></div></div><div class=\"decisions\">";
            for (const auto& mode : { juce::String ("conservative"), juce::String ("strong") })
            {
                const auto label = mode.substring (0, 1).toUpperCase() + mode.substring (1);
                html += "<fieldset><legend>" + label + " decision</legend>";
                for (const auto& value : { juce::String ("pass"), juce::String ("review"), juce::String ("fail") })
                    html += "<label class=\"choice\"><input type=\"radio\" name=\""
                        + id + "-" + mode + "\" value=\"" + value + "\">"
                        + value.substring (0, 1).toUpperCase() + value.substring (1) + "</label>";
                html += "</fieldset>";
            }
            html += "</div><label for=\"" + id + "-comments\">Comments</label><textarea id=\""
                + id + "-comments\" placeholder=\"Artifacts, timing, consonants, formants, vibrato, monitor/headphone notes...\"></textarea></section>";
        }
        html += "<h2>Note timing trials</h2><p class=\"help\">These isolate note movement and vowel duration. Pitch targets remain unchanged.</p>";
        for (const auto& item : timingItems)
        {
            const auto id = htmlEscape (item.id);
            html += "<section class=\"card timing-card\" data-timing=\"" + id
                + "\" data-technique=\"" + htmlEscape (item.technique)
                + "\" data-safety=\"" + htmlEscape (item.safety)
                + "\"><div class=\"top\"><h2>" + htmlEscape (item.label)
                + "</h2><span class=\"badge\">timing</span></div><p class=\"focus\">"
                + htmlEscape (item.focus) + "</p><p class=\"help\">"
                + htmlEscape (item.editSummary)
                + "</p><div class=\"players\"><div class=\"player\"><strong>Source</strong><audio controls preload=\"metadata\" src=\""
                + htmlEscape (item.technique) + "-source.wav\"></audio></div><div class=\"player\"><strong>Timing edit</strong><audio controls preload=\"metadata\" src=\"timing-"
                + id + "-rendered.wav\"></audio></div></div><fieldset><legend>Timing decision</legend>";
            for (const auto& value : { juce::String ("pass"), juce::String ("review"),
                                      juce::String ("fail") })
                html += "<label class=\"choice\"><input type=\"radio\" name=\"timing-"
                    + id + "\" value=\"" + value + "\">"
                    + value.substring (0, 1).toUpperCase() + value.substring (1) + "</label>";
            html += "</fieldset><label for=\"timing-" + id
                + "-comments\">Comments</label><textarea id=\"timing-" + id
                + "-comments\" placeholder=\"Attack placement, vowel stability, consonant clarity, smearing, flutter, clicks...\"></textarea></section>";
        }
        html += R"HTML(
<section class="card"><h2>Session completion</h2><p class="help">Every pitch and timing decision is required. Progress is saved locally in this browser. Export the JSON record when finished.</p><div class="actions"><button class="primary" id="export">Export results JSON</button><button id="copy">Copy results JSON</button><button id="reset">Reset session</button></div><p class="status" id="status" role="status" aria-live="polite"></p></section>
<script>)HTML";
        html += "const sessionId='" + sessionId + "';\n";
        html += R"HTML(const storageKey='dishsoap-vocal-listening-v2-'+sessionId;
const cards=[...document.querySelectorAll('[data-technique]:not([data-timing])')];
const timingCards=[...document.querySelectorAll('[data-timing]')];
const allAudio=[...document.querySelectorAll('audio')];
allAudio.forEach(a=>a.addEventListener('play',()=>allAudio.forEach(b=>{if(a!==b)b.pause()})));
function snapshot(){return {schema:2,feature:'vocal-pitch-correction',sessionId,results:cards.map(card=>{const t=card.dataset.technique;const pick=m=>card.querySelector(`input[name="${t}-${m}"]:checked`)?.value||'';return {technique:t,safety:card.dataset.safety,conservative:pick('conservative'),strong:pick('strong'),comments:card.querySelector('textarea').value.trim()}}),timingResults:timingCards.map(card=>{const id=card.dataset.timing;return {id,technique:card.dataset.technique,safety:card.dataset.safety,decision:card.querySelector(`input[name="timing-${id}"]:checked`)?.value||'',comments:card.querySelector('textarea').value.trim()}})}}
function update(){const data=snapshot();const pitchDone=data.results.reduce((n,r)=>n+(r.conservative?1:0)+(r.strong?1:0),0);const timingDone=data.timingResults.reduce((n,r)=>n+(r.decision?1:0),0);const done=pitchDone+timingDone;const total=cards.length*2+timingCards.length;document.getElementById('progress').textContent=`${done} of ${total} decisions completed`;try{localStorage.setItem(storageKey,JSON.stringify(data))}catch(e){}return {data,done,total}}
function restore(){try{const saved=JSON.parse(localStorage.getItem(storageKey)||'null');if(!saved?.results)return;saved.results.forEach(r=>{const card=cards.find(c=>c.dataset.technique===r.technique);if(!card)return;['conservative','strong'].forEach(m=>{const el=card.querySelector(`input[name="${r.technique}-${m}"][value="${r[m]}"]`);if(el)el.checked=true});card.querySelector('textarea').value=r.comments||''});(saved.timingResults||[]).forEach(r=>{const card=timingCards.find(c=>c.dataset.timing===r.id);if(!card)return;const el=card.querySelector(`input[name="timing-${r.id}"][value="${r.decision}"]`);if(el)el.checked=true;card.querySelector('textarea').value=r.comments||''})}catch(e){}update()}
document.addEventListener('input',update);
function completed(){const state=update();if(state.done===state.total)return state.data;const missing=cards.find(c=>!c.querySelector('input[name$="-conservative"]:checked')||!c.querySelector('input[name$="-strong"]:checked'))||timingCards.find(c=>!c.querySelector('input:checked'));missing?.scrollIntoView({behavior:'smooth',block:'center'});missing?.querySelector('input:not(:checked)')?.focus();document.getElementById('status').textContent='Complete every pitch and timing decision before exporting.';return null}
function jsonText(){const data=completed();if(!data)return null;data.completedAt=new Date().toISOString();return JSON.stringify(data,null,2)}
document.getElementById('export').addEventListener('click',()=>{const text=jsonText();if(!text)return;const url=URL.createObjectURL(new Blob([text],{type:'application/json'}));const a=document.createElement('a');a.href=url;a.download='vocal-pitch-listening-results.json';a.click();URL.revokeObjectURL(url);document.getElementById('status').textContent='Results exported.'});
document.getElementById('copy').addEventListener('click',async()=>{const text=jsonText();if(!text)return;try{await navigator.clipboard.writeText(text);document.getElementById('status').textContent='Results copied.'}catch(e){document.getElementById('status').textContent='Clipboard unavailable here; use Export results JSON.'}});
document.getElementById('reset').addEventListener('click',()=>{if(!confirm('Clear every decision and comment?'))return;try{localStorage.removeItem(storageKey)}catch(e){}document.querySelectorAll('input').forEach(i=>i.checked=false);document.querySelectorAll('textarea').forEach(t=>t.value='');document.getElementById('status').textContent='Session reset.';update()});
restore();
</script></main></body></html>)HTML";
        return outputRoot.getChildFile ("index.html").replaceWithText (html);
    }

    juce::String writeSessionManifest (const juce::File& outputRoot,
                                       const std::vector<ListeningItem>& items,
                                       const std::vector<TimingItem>& timingItems)
    {
        juce::var manifest (new juce::DynamicObject());
        auto* root = manifest.getDynamicObject();
        root->setProperty ("schema", 2);
        root->setProperty ("feature", "vocal-pitch-correction");
        root->setProperty ("renderer_protocol", 7);
        const auto renderOptions = listeningRenderOptions();
        const RenderPlanOptions planOptions;
        juce::var renderer (new juce::DynamicObject());
        auto* rendererObject = renderer.getDynamicObject();
        rendererObject->setProperty (
            "pitch_analysis_window_ms", renderOptions.pitchAnalysisWindowMs);
        rendererObject->setProperty (
            "pitch_interval_ms", renderOptions.pitchIntervalMs);
        rendererObject->setProperty (
            "control_block_samples", renderOptions.controlBlockSamples);
        rendererObject->setProperty (
            "parameter_smoothing_ms", renderOptions.parameterSmoothingMs);
        rendererObject->setProperty (
            "protection_crossfade_ms", renderOptions.protectionCrossfadeMs);
        rendererObject->setProperty (
            "minimum_transition_ms", planOptions.minimumTransitionMs);
        rendererObject->setProperty (
            "maximum_transition_ms", planOptions.maximumTransitionMs);
        rendererObject->setProperty ("target_snap", "nearest-semitone");
        root->setProperty ("renderer", renderer);

        juce::var policies (new juce::DynamicObject());
        juce::var conservative (new juce::DynamicObject());
        conservative.getDynamicObject()->setProperty ("center", 0.35);
        conservative.getDynamicObject()->setProperty ("drift", 0.90);
        conservative.getDynamicObject()->setProperty ("modulation", 1.00);
        conservative.getDynamicObject()->setProperty ("transition", 0.50);
        policies.getDynamicObject()->setProperty ("conservative", conservative);
        juce::var strong (new juce::DynamicObject());
        auto* strongObject = strong.getDynamicObject();
        strongObject->setProperty ("center", 1.00);
        strongObject->setProperty ("default_drift", 0.65);
        strongObject->setProperty ("default_modulation", 0.85);
        strongObject->setProperty ("vibrato_drift", 0.45);
        strongObject->setProperty ("vibrato_modulation", 1.00);
        strongObject->setProperty ("transition", 1.00);
        juce::var detector (new juce::DynamicObject());
        auto* detectorObject = detector.getDynamicObject();
        detectorObject->setProperty (
            "minimum_duration_seconds", minimumVibratoDurationSeconds);
        detectorObject->setProperty (
            "minimum_curve_points", (int) minimumVibratoCurvePoints);
        detectorObject->setProperty ("minimum_residual_rms_semitones",
            minimumVibratoResidualRmsSemitones);
        detectorObject->setProperty (
            "minimum_periodicity", minimumVibratoPeriodicity);
        detectorObject->setProperty ("minimum_rate_hz", minimumVibratoRateHz);
        detectorObject->setProperty ("maximum_rate_hz", maximumVibratoRateHz);
        strongObject->setProperty ("vibrato_detector", detector);
        policies.getDynamicObject()->setProperty ("strong", strong);
        root->setProperty ("policies", policies);
        juce::Array<juce::var> techniques;
        juce::Array<juce::var> timingTrials;
        juce::Array<juce::var> files;
        for (const auto& item : items)
        {
            juce::var technique (new juce::DynamicObject());
            technique.getDynamicObject()->setProperty ("technique", item.technique);
            technique.getDynamicObject()->setProperty ("safety", item.safety);
            technique.getDynamicObject()->setProperty ("focus", item.focus);
            technique.getDynamicObject()->setProperty (
                "vibrato_like_notes", item.vibratoLikeNotes);
            techniques.add (std::move (technique));

            const std::array<std::pair<juce::String, juce::String>, 5> outputs {{
                { "source", item.technique + "-source.wav" },
                { "conservative", item.technique + "-conservative-mono.wav" },
                { "strong", item.technique + "-strong-mono.wav" },
                { "conservative_stereo", item.technique + "-conservative.wav" },
                { "strong_stereo", item.technique + "-strong.wav" }
            }};
            for (const auto& [role, name] : outputs)
            {
                const auto file = outputRoot.getChildFile (name);
                if (! file.existsAsFile()) return {};
                juce::var entry (new juce::DynamicObject());
                entry.getDynamicObject()->setProperty ("technique", item.technique);
                entry.getDynamicObject()->setProperty ("role", role);
                entry.getDynamicObject()->setProperty ("file", name);
                entry.getDynamicObject()->setProperty ("bytes", file.getSize());
                entry.getDynamicObject()->setProperty (
                    "sha256", juce::SHA256 (file).toHexString());
                files.add (std::move (entry));
            }
        }
        for (const auto& item : timingItems)
        {
            juce::var trial (new juce::DynamicObject());
            auto* object = trial.getDynamicObject();
            object->setProperty ("id", item.id);
            object->setProperty ("technique", item.technique);
            object->setProperty ("safety", item.safety);
            object->setProperty ("label", item.label);
            object->setProperty ("focus", item.focus);
            object->setProperty ("edit", item.editSummary);
            timingTrials.add (std::move (trial));
            for (const auto& [role, name] : std::array<std::pair<juce::String, juce::String>, 2> {{
                     { "timing_rendered", "timing-" + item.id + "-rendered.wav" },
                     { "timing_stereo", "timing-" + item.id + "-comparison.wav" } }})
            {
                const auto file = outputRoot.getChildFile (name);
                if (! file.existsAsFile()) return {};
                juce::var entry (new juce::DynamicObject());
                entry.getDynamicObject()->setProperty ("technique", item.technique);
                entry.getDynamicObject()->setProperty ("trial", item.id);
                entry.getDynamicObject()->setProperty ("role", role);
                entry.getDynamicObject()->setProperty ("file", name);
                entry.getDynamicObject()->setProperty ("bytes", file.getSize());
                entry.getDynamicObject()->setProperty (
                    "sha256", juce::SHA256 (file).toHexString());
                files.add (std::move (entry));
            }
        }
        root->setProperty ("techniques", techniques);
        root->setProperty ("timing_trials", timingTrials);
        root->setProperty ("files", files);
        root->setProperty ("sample_rate", 44100);
        root->setProperty ("bits_per_sample", 24);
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

    float differenceRmsDb (const juce::AudioBuffer<float>& source,
                           const juce::AudioBuffer<float>& changed)
    {
        double energy = 0.0;
        const int samples = std::min (source.getNumSamples(), changed.getNumSamples());
        for (int sample = 0; sample < samples; ++sample)
        {
            const double difference = changed.getSample (0, sample)
                - source.getSample (0, sample);
            energy += difference * difference;
        }
        const float rms = samples > 0 ? (float) std::sqrt (energy / samples) : 0.0f;
        return juce::Decibels::gainToDecibels (rms, -120.0f);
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
        juce::File (DISHSOAP_VOCAL_AUDITION_DIR));
    const auto parsed = juce::JSON::parse (fixtureRoot.getChildFile ("manifest.json"));
    const auto* root = parsed.getDynamicObject();
    const auto* fixtures = root != nullptr
        ? root->getProperty ("technique_fixtures").getArray() : nullptr;
    if (root == nullptr || fixtures == nullptr) return 2;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::array<TimingSpec, 3> timingSpecs {{
        { "straight-move", "straight", "Straight: move one note later",
          "The selected note should arrive about 80 ms later without a doubled attack, gap, or pitch change.",
          0.080, 1.0f },
        { "breathy-expand", "breathy", "Breathy: expand one vowel",
          "The vowel should become 18% longer while breath noise stays continuous and adjacent consonants stay crisp.",
          0.0, 1.18f },
        { "spoken-compress", "spoken", "Spoken: compress one voiced region",
          "The selected voiced region should become 18% shorter without chipmunk pitch, flutter, or damaged intelligibility.",
          0.0, 0.82f }
    }};
    std::cout << "| Technique | Notes | Vibrato-like | Voiced frames | Median clarity | Range | Safety | Ambiguous | Jumps | Octave repair | Protected spans | Conservative delta | Strong delta | Timing delta |\n"
              << "|---|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|\n";
    int rendered = 0;
    std::vector<ListeningItem> listeningItems;
    std::vector<TimingItem> timingItems;
    for (const auto& item : *fixtures)
    {
        const auto* fixture = item.getDynamicObject();
        if (fixture == nullptr) continue;
        const auto technique = fixture->getProperty ("technique").toString();
        const auto inputFile = fixtureRoot.getChildFile (
            fixture->getProperty ("file").toString());
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (inputFile));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return 3;
        juce::AudioBuffer<float> decoded ((int) reader->numChannels,
                                          (int) reader->lengthInSamples);
        if (! reader->read (&decoded, 0, decoded.getNumSamples(), 0, true, true)) return 3;
        juce::AudioBuffer<float> mono (1, decoded.getNumSamples());
        mono.clear();
        for (int channel = 0; channel < decoded.getNumChannels(); ++channel)
            mono.addFrom (0, 0, decoded, channel, 0, decoded.getNumSamples(),
                          1.0f / (float) decoded.getNumChannels());

        Options options;
        options.frameSize = 2048;
        options.hopSize = 384;
        options.minHz = 65.0f;
        options.maxHz = 1100.0f;
        options.clarityThreshold = 0.58f;
        options.noteSplitSemitones = 0.85f;
        const auto analysis = analyse (mono.getReadPointer (0), mono.getNumSamples(),
                                       reader->sampleRate, options);
        const int vibratoLikeNotes = (int) std::count_if (
            analysis.notes.begin(), analysis.notes.end(), [] (const auto& note)
            {
                return pitchModulationProfile (note).isVibratoLike();
            });
        if ((technique == "vibrato" && vibratoLikeNotes < 7)
            || (technique != "vibrato" && vibratoLikeNotes != 0))
        {
            std::cerr << "Protocol-7 vibrato calibration did not separate the canonical techniques.\n";
            return 10;
        }
        std::vector<ProtectedSpan> protectedSpans;
        for (const auto& span : analysis.unpitched)
            protectedSpans.push_back ({ span.startSeconds, span.endSeconds });
        const auto renderOptions = listeningRenderOptions();
        RenderPlanOptions pitchPlanOptions;
        // Keep unsafe fixtures available as manual renderer stress cases while
        // exercising the same note transitions and dry-tail contract used by
        // production preview/bounce. Automatic mapping remains blocked there.
        pitchPlanOptions.automaticEditing = false;
        const auto conservativeResult = renderNoteEdits (
            mono, reader->sampleRate, analysis, makePitchEdits (analysis, false),
            pitchPlanOptions, renderOptions);
        const auto strongResult = renderNoteEdits (
            mono, reader->sampleRate, analysis, makePitchEdits (analysis, true),
            pitchPlanOptions, renderOptions);
        if (! conservativeResult.rendered || ! strongResult.rendered) return 8;
        const auto& conservative = conservativeResult.audio;
        const auto& strong = strongResult.audio;
        std::optional<TimingRender> timingRender;
        for (const auto& spec : timingSpecs)
            if (spec.technique == technique)
            {
                timingRender = makeTimingRender (
                    spec, analysis, mono, reader->sampleRate, renderOptions);
                if (! timingRender.has_value()) return 7;
                break;
            }
        float commonPeak = std::max ({
            mono.getMagnitude (0, 0, mono.getNumSamples()),
            conservative.getMagnitude (0, 0, conservative.getNumSamples()),
            strong.getMagnitude (0, 0, strong.getNumSamples()) });
        if (timingRender.has_value())
            commonPeak = std::max (commonPeak, timingRender->audio.getMagnitude (
                0, 0, timingRender->audio.getNumSamples()));
        const float auditionGain = juce::Decibels::decibelsToGain (-2.0f)
            / std::max (commonPeak, 1.0e-6f);
        if (! writeComparison (outputRoot.getChildFile (technique + "-conservative.wav"),
                               mono, conservative, reader->sampleRate, auditionGain)
            || ! writeComparison (outputRoot.getChildFile (technique + "-strong.wav"),
                                  mono, strong, reader->sampleRate, auditionGain)
            || ! writeMono (outputRoot.getChildFile (technique + "-source.wav"),
                            mono, reader->sampleRate, auditionGain)
            || ! writeMono (outputRoot.getChildFile (technique + "-conservative-mono.wav"),
                            conservative, reader->sampleRate, auditionGain)
            || ! writeMono (outputRoot.getChildFile (technique + "-strong-mono.wav"),
                            strong, reader->sampleRate, auditionGain))
            return 4;
        if (timingRender.has_value())
        {
            const auto stem = "timing-" + timingRender->item.id;
            if (! writeMono (outputRoot.getChildFile (stem + "-rendered.wav"),
                             timingRender->audio, reader->sampleRate, auditionGain)
                || ! writeComparison (outputRoot.getChildFile (stem + "-comparison.wav"),
                                      mono, timingRender->audio,
                                      reader->sampleRate, auditionGain))
                return 4;
            timingItems.push_back (timingRender->item);
        }

        std::vector<float> clarities;
        int voiced = 0;
        float lowest = std::numeric_limits<float>::infinity();
        float highest = -std::numeric_limits<float>::infinity();
        for (const auto& frame : analysis.frames)
            if (frame.kind == FrameKind::voiced)
            {
                ++voiced;
                clarities.push_back (frame.clarity);
                lowest = std::min (lowest, frame.midi);
                highest = std::max (highest, frame.midi);
            }
        const float medianClarity = median (std::move (clarities));
        const auto range = voiced > 0 ? juce::String (lowest, 1) + "-" + juce::String (highest, 1)
                                      : juce::String ("none");
        const auto safety = analysis.suitability.level == SuitabilityLevel::suitable
            ? "suitable" : analysis.suitability.level == SuitabilityLevel::review
                ? "review" : "unsuitable";
        listeningItems.push_back ({ technique, safety,
            listeningFocus (technique), vibratoLikeNotes });
        std::cout << "| " << technique << " | " << analysis.notes.size()
                  << " | " << vibratoLikeNotes
                  << " | " << voiced << "/" << analysis.frames.size()
                  << " | " << juce::String (medianClarity, 3)
                  << " | " << range << " | " << safety
                  << " | " << juce::String (analysis.suitability.ambiguousFrameRatio * 100.0f, 1) << "%"
                  << " | " << juce::String (analysis.suitability.discontinuityRate * 100.0f, 1) << "%"
                  << " | " << juce::String (analysis.suitability.octaveCorrectionRate * 100.0f, 1) << "%"
                  << " | " << protectedSpans.size()
                  << " | " << juce::String (differenceRmsDb (mono, conservative), 1) << " dBFS"
                  << " | " << juce::String (differenceRmsDb (mono, strong), 1) << " dBFS"
                  << " | " << (timingRender.has_value()
                        ? juce::String (differenceRmsDb (mono, timingRender->audio), 1) + " dBFS"
                        : juce::String ("-")) << " |\n";
        ++rendered;
    }
    if (timingItems.size() != timingSpecs.size())
        return 7;
    const auto sessionId = writeSessionManifest (
        outputRoot, listeningItems, timingItems);
    if (sessionId.isEmpty()
        || ! writeListeningPage (outputRoot, listeningItems, timingItems, sessionId))
        return 6;
    std::cout << "\nRendered " << rendered << " techniques to "
              << outputRoot.getFullPathName() << "\n"
              << "Session ID: " << sessionId << "\n"
              << "Open index.html for the accessible review session. Stereo files remain source-left/corrected-right.\n";
    return rendered == fixtures->size() ? 0 : 5;
}
