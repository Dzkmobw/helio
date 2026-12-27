/*
    This file is part of Helio music sequencer.

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program. If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

class ProjectNode;

#include "RenderFormat.h"

namespace AgentEngine
{
    struct AudioExportOptions final
    {
        RenderFormat format = RenderFormat::WAV;
        double targetSampleRate = 16000.0;
        int numChannels = 1;
        double maxDurationSeconds = 30.0;
        float tailPaddingBeats = 1.f;
        float silenceThresholdRms = 0.005f;
    };

    struct BarLoudness final
    {
        int bar = 1;
        float rms = 0.f;
        float rmsDbfs = -100.f;
        bool isSilent = true;
    };

    struct AudioStats final
    {
        double durationSeconds = 0.0;
        double sampleRate = 0.0;
        int numChannels = 0;
        int64 fileSizeBytes = 0;
        float peakLinear = 0.f;
        float peakDbfs = -100.f;
        int clippingSamples = 0;
        Array<BarLoudness> bars;
        Array<int> silentBars;

        String toSummaryString() const;
        var toVar() const;
    };

    struct AudioExportResult final
    {
        bool success = false;
        bool truncated = false;
        String errorMessage;
        File outputFile;
        String mimeType;
        AudioStats stats;
    };

    class AudioExporter final
    {
    public:

        // Returns MIME type string for RenderFormat.
        static String getMimeType(RenderFormat format);
        static String getFileExtension(RenderFormat format);

        // Computes peak/clipping/per-bar RMS statistics on an in-memory mono buffer.
        static AudioStats analyzeBuffer(const AudioBuffer<float> &monoBuffer,
            double sampleRate,
            const Array<std::pair<int, Range<double>>> &barTimeRangesSec,
            float silenceThresholdRms = 0.005f);

        // Mixes to mono, resamples with LagrangeInterpolator to targetSampleRate,
        // writes WAV/FLAC/OGG 16-bit file, and computes AudioStats.
        static AudioExportResult transcodeAndAnalyzeBuffer(
            const AudioBuffer<float> &sourceBuffer,
            double sourceSampleRate,
            const File &outputFile,
            const AudioExportOptions &options,
            const Array<std::pair<int, Range<double>>> &barTimeRangesSec);

        // Reads sourceWavFile from disk, then transcodes and analyzes it.
        static AudioExportResult transcodeAndAnalyzeFile(
            const File &sourceWavFile,
            const File &outputFile,
            const AudioExportOptions &options,
            const Array<std::pair<int, Range<double>>> &barTimeRangesSec);

        // Helper for bar time ranges given a constant/piecewise start/end beat map.
        static Array<std::pair<int, Range<double>>> buildBarTimeRanges(
            const ProjectNode &project,
            int startBar, int endBar,
            double startTimeOffsetSec);

        // Starts range rendering on the message thread (does NOT block the message thread waiting).
        static bool beginRenderRange(ProjectNode &project,
            float startBeat, float endBeat,
            const File &rawWavTarget,
            const AudioExportOptions &options,
            bool &outTruncated,
            float &outActualEndBeat,
            String &outError);

        // Waits for an active render to finish on a NON-message thread (polls isRendering every 50ms),
        // then transcodes & analyzes the resulting WAV.
        static AudioExportResult waitAndFinishRender(ProjectNode &project,
            const File &rawWavFile,
            const File &finalOutputFile,
            const AudioExportOptions &options,
            const Array<std::pair<int, Range<double>>> &barTimeRangesSec,
            std::atomic<bool> *cancelFlag = nullptr,
            int maxWaitMs = 60000);
    };
}
