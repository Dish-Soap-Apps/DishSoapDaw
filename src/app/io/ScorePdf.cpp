#include <juce_core/juce_core.h>

#include "ScorePdf.h"

#include "../model/ScoreNotation.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <sstream>

namespace dishsoap::scorepdf
{
    namespace
    {
        constexpr double margin = 42.0;
        constexpr double systemHeight = 144.0;

        std::string number (double value)
        {
            std::ostringstream stream;
            stream << std::fixed << std::setprecision (2) << value;
            return stream.str();
        }

        std::string pdfText (const std::string& value)
        {
            std::string out;
            out.reserve (value.size());
            for (const char character : value)
            {
                const auto ch = (unsigned char) character;
                if (ch == '(' || ch == ')' || ch == '\\') out += '\\';
                out += ch >= 32 && ch < 127 ? (char) ch : '?';
            }
            return out;
        }

        struct Canvas
        {
            explicit Canvas (double pageHeightIn) : pageHeight (pageHeightIn) {}

            double py (double fromTop) const noexcept { return pageHeight - fromTop; }

            void line (double x1, double y1, double x2, double y2, double width = 0.7)
            {
                content += number (width) + " w " + number (x1) + " " + number (py (y1))
                    + " m " + number (x2) + " " + number (py (y2)) + " l S\n";
            }

            void text (double x, double y, double size, const std::string& value, bool bold = false)
            {
                content += "BT /" + std::string (bold ? "F2" : "F1") + " " + number (size)
                    + " Tf " + number (x) + " " + number (py (y)) + " Td ("
                    + pdfText (value) + ") Tj ET\n";
            }

            void filledRect (double x, double y, double width, double height)
            {
                content += number (x) + " " + number (py (y + height)) + " "
                    + number (width) + " " + number (height) + " re f\n";
            }

            void ellipse (double cx, double cy, double rx, double ry, bool fill)
            {
                constexpr double k = 0.5522847498;
                const auto y = [this] (double fromTop) { return py (fromTop); };
                content += number (cx + rx) + " " + number (y (cy)) + " m "
                    + number (cx + rx) + " " + number (y (cy - k * ry)) + " "
                    + number (cx + k * rx) + " " + number (y (cy - ry)) + " "
                    + number (cx) + " " + number (y (cy - ry)) + " c "
                    + number (cx - k * rx) + " " + number (y (cy - ry)) + " "
                    + number (cx - rx) + " " + number (y (cy - k * ry)) + " "
                    + number (cx - rx) + " " + number (y (cy)) + " c "
                    + number (cx - rx) + " " + number (y (cy + k * ry)) + " "
                    + number (cx - k * rx) + " " + number (y (cy + ry)) + " "
                    + number (cx) + " " + number (y (cy + ry)) + " c "
                    + number (cx + k * rx) + " " + number (y (cy + ry)) + " "
                    + number (cx + rx) + " " + number (y (cy + k * ry)) + " "
                    + number (cx + rx) + " " + number (y (cy)) + " c "
                    + (fill ? "f\n" : "S\n");
            }

            void curve (double x1, double y1, double cx1, double cy1,
                        double cx2, double cy2, double x2, double y2, double width = 0.7)
            {
                content += number (width) + " w " + number (x1) + " " + number (py (y1))
                    + " m " + number (cx1) + " " + number (py (cy1)) + " "
                    + number (cx2) + " " + number (py (cy2)) + " "
                    + number (x2) + " " + number (py (y2)) + " c S\n";
            }

            double pageHeight;
            std::string content { "0 0 0 RG 0 0 0 rg\n" };
        };

        void drawClef (Canvas& canvas, double x, double top, bool bass)
        {
            if (bass)
            {
                canvas.curve (x + 8.0, top + 4.0, x - 2.0, top + 3.0,
                              x - 2.0, top + 26.0, x + 5.0, top + 25.0, 1.15);
                canvas.curve (x + 5.0, top + 25.0, x + 13.0, top + 22.0,
                              x + 14.0, top + 10.0, x + 7.0, top + 8.0, 1.15);
                canvas.ellipse (x + 17.0, top + 11.0, 1.3, 1.3, true);
                canvas.ellipse (x + 17.0, top + 18.0, 1.3, 1.3, true);
                return;
            }
            canvas.curve (x + 9.0, top + 31.0, x - 3.0, top + 24.0,
                          x + 2.0, top + 9.0, x + 11.0, top + 12.0, 1.05);
            canvas.curve (x + 11.0, top + 12.0, x + 19.0, top + 16.0,
                          x + 15.0, top + 25.0, x + 7.0, top + 23.0, 1.05);
            canvas.curve (x + 7.0, top + 23.0, x, top + 21.0,
                          x + 2.0, top + 13.0, x + 10.0, top + 4.0, 1.05);
            canvas.curve (x + 10.0, top + 4.0, x + 14.0, top - 1.0,
                          x + 13.0, top + 36.0, x + 8.0, top + 38.0, 1.05);
            canvas.ellipse (x + 7.0, top + 24.0, 2.0, 1.6, false);
        }

        std::string buildPdf (const Layout& layout, const std::vector<std::string>& streams)
        {
            const int pageCount = (int) streams.size();
            const int firstPageObject = 5;
            std::vector<std::string> objects ((size_t) (4 + pageCount * 2));
            objects[0] = "<< /Type /Catalog /Pages 2 0 R >>";

            std::string kids;
            for (int page = 0; page < pageCount; ++page)
                kids += std::to_string (firstPageObject + page * 2) + " 0 R ";
            objects[1] = "<< /Type /Pages /Count " + std::to_string (pageCount)
                + " /Kids [ " + kids + "] >>";
            objects[2] = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>";
            objects[3] = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >>";

            for (int page = 0; page < pageCount; ++page)
            {
                const int pageObject = firstPageObject + page * 2;
                const int contentObject = pageObject + 1;
                objects[(size_t) pageObject - 1] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                    + number (layout.pageWidth) + " " + number (layout.pageHeight)
                    + "] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents "
                    + std::to_string (contentObject) + " 0 R >>";
                const auto& stream = streams[(size_t) page];
                objects[(size_t) contentObject - 1] = "<< /Length "
                    + std::to_string (stream.size()) + " >>\nstream\n" + stream + "endstream";
            }

            std::string pdf = "%PDF-1.4\n%DishSoap\n";
            std::vector<size_t> offsets (objects.size() + 1, 0);
            for (size_t index = 0; index < objects.size(); ++index)
            {
                offsets[index + 1] = pdf.size();
                pdf += std::to_string (index + 1) + " 0 obj\n" + objects[index] + "\nendobj\n";
            }
            const size_t xref = pdf.size();
            pdf += "xref\n0 " + std::to_string (objects.size() + 1)
                + "\n0000000000 65535 f \n";
            for (size_t index = 1; index < offsets.size(); ++index)
            {
                std::ostringstream offset;
                offset << std::setw (10) << std::setfill ('0') << offsets[index];
                pdf += offset.str() + " 00000 n \n";
            }
            pdf += "trailer\n<< /Size " + std::to_string (objects.size() + 1)
                + " /Root 1 0 R >>\nstartxref\n" + std::to_string (xref) + "\n%%EOF\n";
            return pdf;
        }

        const MeasureLayout* measureForQuarter (const Layout& layout, double quarter)
        {
            for (const auto& measure : layout.measures)
                if (quarter >= measure.startQuarter - 1.0e-8
                    && quarter < measure.endQuarter - 1.0e-8)
                    return &measure;
            return layout.measures.empty() ? nullptr : &layout.measures.back();
        }

        double noteX (const MeasureLayout& measure, double quarter)
        {
            const double fraction = std::clamp ((quarter - measure.startQuarter)
                / std::max (1.0e-9, measure.endQuarter - measure.startQuarter), 0.0, 1.0);
            return measure.x + 13.0 + fraction * std::max (8.0, measure.width - 20.0);
        }

        double noteY (const Note& note, const SystemLayout& system,
                      const music::KeySignatureMap& keyMap)
        {
            const bool bass = note.staff == 1 || (note.staff < 0 && note.midi < 60);
            const auto key = keyMap.atQuarter (note.startQuarter);
            const auto pitch = notation::spellPitch (note.midi,
                notation::keyPrefersFlats (key.root, key.mode));
            const auto clef = bass ? notation::Clef::bass : notation::Clef::treble;
            const int step = notation::staffStep (pitch, clef);
            const double staffTop = system.y + (bass ? 94.0 : 42.0);
            return staffTop + 28.0 - step * 3.5;
        }
    }

    Layout paginate (double scoreEndQuarter, const music::TimeSignatureMap& meterMap,
                     const Options& requested)
    {
        Options options = requested;
        options.measuresPerSystem = std::clamp (options.measuresPerSystem, 1, 8);
        Layout layout;
        if (options.paper == Paper::letter)
        {
            layout.pageWidth = 612.0;
            layout.pageHeight = 792.0;
        }
        if (options.landscape) std::swap (layout.pageWidth, layout.pageHeight);

        const double end = std::max (0.001, scoreEndQuarter);
        double quarter = 0.0;
        int measureNumber = 1;
        while (quarter < end - 1.0e-8 || layout.measures.empty())
        {
            double next = meterMap.nextBarAtOrAfter (quarter + 1.0e-7);
            if (! std::isfinite (next) || next <= quarter + 1.0e-8)
                next = quarter + std::max (0.25, meterMap.quartersPerBarAt (quarter));
            layout.measures.push_back ({ measureNumber++, 0, 0, quarter, next, 0.0, 0.0 });
            quarter = next;
        }

        const double notationLeft = margin + 45.0;
        const double notationWidth = layout.pageWidth - notationLeft - margin;
        int page = 0;
        double y = 92.0;
        for (size_t first = 0; first < layout.measures.size();)
        {
            if (y + systemHeight > layout.pageHeight - 42.0)
            {
                ++page;
                y = 58.0;
            }
            SystemLayout system;
            system.page = page;
            system.index = (int) layout.systems.size();
            system.y = y;
            const size_t count = std::min ((size_t) options.measuresPerSystem,
                                           layout.measures.size() - first);
            const double measureWidth = notationWidth / (double) count;
            for (size_t offset = 0; offset < count; ++offset)
            {
                auto& measure = layout.measures[first + offset];
                measure.page = page;
                measure.system = system.index;
                measure.x = notationLeft + (double) offset * measureWidth;
                measure.width = measureWidth;
                system.measures.push_back ((int) (first + offset));
            }
            layout.systems.push_back (std::move (system));
            first += count;
            y += systemHeight;
        }
        layout.pageCount = page + 1;
        return layout;
    }

    Result render (const std::vector<Note>& notes, const music::TimeSignatureMap& meterMap,
                   const music::KeySignatureMap& keyMap, const Options& options)
    {
        Result result;
        if (notes.size() > 500000)
        {
            result.error = "The score exceeds the 500,000-note PDF safety limit.";
            return result;
        }
        double endQuarter = 0.0;
        for (const auto& note : notes)
            if (std::isfinite (note.startQuarter) && std::isfinite (note.lengthQuarters))
                endQuarter = std::max (endQuarter, note.startQuarter + note.lengthQuarters);
        result.layout = paginate (endQuarter, meterMap, options);

        std::vector<Canvas> pages;
        for (int page = 0; page < result.layout.pageCount; ++page)
            pages.emplace_back (result.layout.pageHeight);

        for (int page = 0; page < result.layout.pageCount; ++page)
        {
            auto& canvas = pages[(size_t) page];
            if (page == 0)
            {
                canvas.text (margin, 38.0, 20.0, options.title.empty() ? "Untitled score" : options.title, true);
                if (! options.subtitle.empty()) canvas.text (margin, 58.0, 9.0, options.subtitle);
            }
            else canvas.text (margin, 30.0, 9.0, options.title, true);
            canvas.text (result.layout.pageWidth - 70.0, result.layout.pageHeight - 22.0,
                         8.0, "Page " + std::to_string (page + 1));
        }

        for (const auto& system : result.layout.systems)
        {
            auto& canvas = pages[(size_t) system.page];
            const double left = margin;
            const double right = result.layout.pageWidth - margin;
            const double treble = system.y + 42.0;
            const double bass = system.y + 94.0;
            drawClef (canvas, left + 13.0, treble - 5.0, false);
            drawClef (canvas, left + 12.0, bass, true);
            for (int line = 0; line < 5; ++line)
            {
                canvas.line (left + 45.0, treble + line * 7.0, right, treble + line * 7.0, 0.45);
                canvas.line (left + 45.0, bass + line * 7.0, right, bass + line * 7.0, 0.45);
            }
            canvas.line (left + 45.0, treble, left + 45.0, bass + 28.0, 1.0);

            for (const int measureIndex : system.measures)
            {
                const auto& measure = result.layout.measures[(size_t) measureIndex];
                const double x = measure.x;
                canvas.line (x, treble, x, bass + 28.0, 0.65);
                canvas.text (x + 3.0, treble - 8.0, 7.0, std::to_string (measure.number));
                const auto signature = meterMap.atQuarter (measure.startQuarter);
                const bool mapChange = measure.number == 1 || std::any_of (
                    meterMap.points.begin(), meterMap.points.end(), [&measure] (const auto& point)
                    { return std::abs (point.quarter - measure.startQuarter) < 1.0e-7; });
                if (mapChange)
                {
                    canvas.text (x + 4.0, treble + 11.0, 10.0, std::to_string (signature.num), true);
                    canvas.text (x + 4.0, treble + 24.0, 10.0, std::to_string (signature.den), true);
                    canvas.text (x + 4.0, bass + 11.0, 10.0, std::to_string (signature.num), true);
                    canvas.text (x + 4.0, bass + 24.0, 10.0, std::to_string (signature.den), true);
                }
                for (int staff = 0; staff < 2; ++staff)
                {
                    const bool occupied = std::any_of (notes.begin(), notes.end(),
                        [&measure, staff] (const Note& note)
                        {
                            const bool onBass = note.staff == 1 || (note.staff < 0 && note.midi < 60);
                            return (onBass ? 1 : 0) == staff
                                && note.startQuarter < measure.endQuarter - 1.0e-8
                                && note.startQuarter + note.lengthQuarters
                                    > measure.startQuarter + 1.0e-8;
                        });
                    if (! occupied)
                    {
                        const double staffTop = staff == 0 ? treble : bass;
                        canvas.filledRect (x + measure.width * 0.5 - 4.5,
                                           staffTop + 7.0, 9.0, 3.2);
                    }
                }
            }
            canvas.line (right, treble, right, bass + 28.0, 1.15);
        }

        std::map<int, std::vector<std::pair<double, double>>> slurPoints;
        std::map<int, std::vector<std::pair<double, double>>> tupletPoints;
        for (const auto& note : notes)
        {
            if (! std::isfinite (note.startQuarter) || ! std::isfinite (note.lengthQuarters)
                || note.midi < 0 || note.midi > 127 || note.lengthQuarters <= 0.0)
                continue;
            const bool bassStaff = note.staff == 1 || (note.staff < 0 && note.midi < 60);
            const auto clef = bassStaff ? notation::Clef::bass : notation::Clef::treble;

            struct PrintedFragment { int page = 0, system = 0; double x = 0.0, y = 0.0; };
            std::vector<PrintedFragment> printed;
            const auto fragments = notation::decomposeRhythmMapped (
                note.startQuarter, note.lengthQuarters, meterMap);
            for (const auto& fragment : fragments)
            {
                const auto* measure = measureForQuarter (result.layout, fragment.startQuarter);
                if (measure == nullptr) continue;
                const auto& system = result.layout.systems[(size_t) measure->system];
                auto& canvas = pages[(size_t) measure->page];
                const double x = noteX (*measure, fragment.startQuarter);
                const double y = noteY (note, system, keyMap);
                const auto key = keyMap.atQuarter (fragment.startQuarter);
                const auto spelling = notation::spellPitch (note.midi,
                    notation::keyPrefersFlats (key.root, key.mode));
                const int step = notation::staffStep (spelling, clef);
                const double staffTop = system.y + (bassStaff ? 94.0 : 42.0);
                if (step < 0)
                    for (int ledger = -2; ledger >= step; ledger -= 2)
                        canvas.line (x - 7.0, staffTop + 28.0 - ledger * 3.5,
                                     x + 7.0, staffTop + 28.0 - ledger * 3.5, 0.55);
                else if (step > 8)
                    for (int ledger = 10; ledger <= step; ledger += 2)
                        canvas.line (x - 7.0, staffTop + 28.0 - ledger * 3.5,
                                     x + 7.0, staffTop + 28.0 - ledger * 3.5, 0.55);
                canvas.ellipse (x, y, 4.7, 3.2, ! fragment.duration.openHead());
                if (fragment.duration.hasStem())
                    canvas.line (x + 4.3, y, x + 4.3, y - 24.0, 0.8);
                for (int flag = 0; flag < fragment.duration.flags(); ++flag)
                    canvas.curve (x + 4.3, y - 24.0 + flag * 5.0,
                                  x + 12.0, y - 20.0 + flag * 5.0,
                                  x + 12.0, y - 12.0 + flag * 5.0,
                                  x + 6.0, y - 10.0 + flag * 5.0, 0.9);
                for (int dot = 0; dot < fragment.duration.dots; ++dot)
                    canvas.ellipse (x + 9.0 + dot * 3.5, y - 0.5, 1.0, 1.0, true);
                if (spelling.accidental != 0 && ! fragment.tiedFromPrevious)
                    canvas.text (x - 11.0, y + 3.0, 9.0,
                                 spelling.accidental < 0 ? "b" : "#");
                printed.push_back ({ measure->page, measure->system, x, y });
            }
            for (size_t index = 1; index < printed.size(); ++index)
            {
                const auto& from = printed[index - 1];
                const auto& to = printed[index];
                if (from.system == to.system)
                    pages[(size_t) from.page].curve (from.x + 5.0, from.y + 5.0,
                        from.x + (to.x - from.x) * 0.3, from.y + 13.0,
                        from.x + (to.x - from.x) * 0.7, to.y + 13.0,
                        to.x - 5.0, to.y + 5.0, 0.65);
                else
                {
                    const double right = result.layout.pageWidth - margin;
                    pages[(size_t) from.page].curve (from.x + 5.0, from.y + 5.0,
                        from.x + (right - from.x) * 0.35, from.y + 12.0,
                        from.x + (right - from.x) * 0.75, from.y + 12.0,
                        right, from.y + 5.0, 0.65);
                    const double left = margin + 45.0;
                    pages[(size_t) to.page].curve (left, to.y + 5.0,
                        left + (to.x - left) * 0.25, to.y + 12.0,
                        left + (to.x - left) * 0.65, to.y + 12.0,
                        to.x - 5.0, to.y + 5.0, 0.65);
                }
            }
            if (printed.empty()) continue;
            const auto& onset = printed.front();
            auto& canvas = pages[(size_t) onset.page];
            const auto& system = result.layout.systems[(size_t) onset.system];
            const double x = onset.x;
            const double y = onset.y;
            if (! note.articulation.empty())
            {
                const std::string mark = note.articulation == "staccato" ? "."
                    : note.articulation == "tenuto" ? "-"
                    : note.articulation == "accent" ? ">" : "^";
                canvas.text (x - 2.0, y - 9.0, 8.0, mark, true);
            }
            if (! note.dynamic.empty()) canvas.text (x - 4.0, system.y + 136.0, 9.0, note.dynamic, true);
            if (! note.text.empty()) canvas.text (x - 4.0,
                note.textAbove ? system.y + 24.0 : system.y + 143.0, 8.0, note.text);
            for (const int group : notation::parsePositiveGroupIds (note.slurs))
                slurPoints[group].push_back ({ x + onset.page * 10000.0, y });
            for (const auto& membership : notation::parseTupletMemberships (note.tuplets))
                tupletPoints[membership.group].push_back ({ x + onset.page * 10000.0, y });
        }

        for (const auto& [group, points] : slurPoints)
        {
            (void) group;
            if (points.size() < 2) continue;
            const int firstPage = (int) std::floor (points.front().first / 10000.0);
            const int lastPage = (int) std::floor (points.back().first / 10000.0);
            if (firstPage != lastPage) continue;
            const double x1 = std::fmod (points.front().first, 10000.0);
            const double x2 = std::fmod (points.back().first, 10000.0);
            const double y = std::min (points.front().second, points.back().second) - 10.0;
            pages[(size_t) firstPage].curve (x1, y, x1 + (x2 - x1) * 0.3, y - 12.0,
                                             x1 + (x2 - x1) * 0.7, y - 12.0, x2, y, 0.7);
        }
        for (const auto& [group, points] : tupletPoints)
        {
            (void) group;
            if (points.size() < 2) continue;
            const int firstPage = (int) std::floor (points.front().first / 10000.0);
            const int lastPage = (int) std::floor (points.back().first / 10000.0);
            if (firstPage != lastPage) continue;
            const double x1 = std::fmod (points.front().first, 10000.0);
            const double x2 = std::fmod (points.back().first, 10000.0);
            const double y = std::min (points.front().second, points.back().second) - 18.0;
            pages[(size_t) firstPage].line (x1, y, x2, y, 0.6);
            pages[(size_t) firstPage].text ((x1 + x2) * 0.5 - 3.0, y - 2.0, 7.0, "3", true);
        }

        std::vector<std::string> streams;
        for (auto& page : pages) streams.push_back (std::move (page.content));
        result.bytes = buildPdf (result.layout, streams);
        return result;
    }
}
