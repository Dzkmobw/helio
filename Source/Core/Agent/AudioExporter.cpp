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

#include "Common.h"
#include "AudioExporter.h"
#include "ProjectNode.h"
#include "Transport.h"
#include "ContextBuilder.h"
#include "MusicNotation.h"

namespace AgentEngine::Detail::Audio
{
    inline float linearToDbfs(float linear) noexcept
    {
        if (linear <= 1e-5f)
        {
            return -100.f;
        }
        return 20.f * std::log10(linear);
    }

    inline UniquePointer<AudioFormat> createWriterFormat(RenderFormat format)
    {
        switch (format)
        {
            case RenderFormat::FLAC: return make<FlacAudioFormat>();
            case RenderFormat::OGG:  return make<OggVorbisAudioFormat>();
            case RenderFormat::WAV:
            default:                 return make<WavAudioFormat>();
        }
    }

    inline AudioBuffer<float> mixToMono(const AudioBuffer<float> &source)
    {
        const int numSamples = source.getNumSamples();
        const int numChannels = source.getNumChannels();
        AudioBuffer<float> mono(1, numSamples);
        mono.clear();

        if (numChannels <= 0 || numSamples <= 0)
        {
            return mono;
        }

        const float gain = 1.f / static_cast<float>(numChannels);
        for (int ch = 0; ch < numChannels; ++ch)
        {
            mono.addFrom(0, 0, source, ch, 0, numSamples, gain);
        }
        return mono;
    }

    inline AudioBuffer<float> resampleMono(const AudioBuffer<float> &mono,
        double sourceRate, double targetRate)
    {
        if (mono.getNumSamples() <= 0 || sourceRate <= 0.0 || targetRate <= 0.0)
        {
            return AudioBuffer<float>(1, 0);
        }

        if (std::abs(sourceRate - targetRate) < 1.0)
        {
            AudioBuffer<float> copy(1, mono.getNumSamples());
            copy.copyFrom(0, 0, mono, 0, 0, mono.getNumSamples());
            return copy;
        }

        const double ratio = sourceRate / targetRate;
        const int outSamples = jmax(1, static_cast<int>(std::floor(mono.getNumSamples() / ratio)));
        AudioBuffer<float> resampled(1, outSamples);

        LagrangeInterpolator interpolator;
        interpolator.process(ratio,
            mono.getReadPointer(0),
            resampled.getWritePointer(0),
            outSamples);

        return resampled;
    }
}

namespace AgentEngine
{
    String AudioStats::toSummaryString() const
    {
        StringArray parts;
        parts.add(String(this->durationSeconds, 2) + "s");
        parts.add("peak " + String(this->peakDbfs, 1) + " dBFS");
        if (this->clippingSamples > 0)
        {
            parts.add("clipping " + String(this->clippingSamples) + " samples");
        }
        if (!this->silentBars.isEmpty())
        {
            StringArray sBars;
            for (int b : this->silentBars)
            {
                sBars.add(String(b));
            }
            parts.add("silent bars: " + sBars.joinIntoString(", "));
        }
        return parts.joinIntoString(" · ");
    }

    var AudioStats::toVar() const
    {
        auto *obj = new DynamicObject();
        obj->setProperty("duration_seconds", this->durationSeconds);
        obj->setProperty("sample_rate", this->sampleRate);
        obj->setProperty("channels", this->numChannels);
        obj->setProperty("file_size_bytes", this->fileSizeBytes);
        obj->setProperty("peak_dbfs", this->peakDbfs);
        obj->setProperty("clipping_samples", this->clippingSamples);

        Array<var> barArr;
        for (const auto &b : this->bars)
        {
            auto *bo = new DynamicObject();
            bo->setProperty("bar", b.bar);
            bo->setProperty("rms", b.rms);
            bo->setProperty("rms_dbfs", b.rmsDbfs);
            bo->setProperty("silent", b.isSilent);
            barArr.add(var(bo));
        }
        obj->setProperty("bars", barArr);

        Array<var> silentArr;
        for (int b : this->silentBars)
        {
            silentArr.add(b);
        }
        obj->setProperty("silent_bars", silentArr);
        return var(obj);
    }

    String AudioExporter::getMimeType(RenderFormat format)
    {
        switch (format)
        {
            case RenderFormat::FLAC: return "audio/flac";
            case RenderFormat::OGG:  return "audio/ogg";
            case RenderFormat::WAV:
            default:                 return "audio/wav";
        }
    }

    String AudioExporter::getFileExtension(RenderFormat format)
    {
        switch (format)
        {
            case RenderFormat::FLAC: return ".flac";
            case RenderFormat::OGG:  return ".ogg";
            case RenderFormat::WAV:
            default:                 return ".wav";
        }
    }

    AudioStats AudioExporter::analyzeBuffer(const AudioBuffer<float> &monoBuffer,
        double sampleRate,
        const Array<std::pair<int, Range<double>>> &barTimeRangesSec,
        float silenceThresholdRms)
    {
        AudioStats stats;
        const int numSamples = monoBuffer.getNumSamples();
        stats.sampleRate = sampleRate;
        stats.numChannels = monoBuffer.getNumChannels();
        stats.durationSeconds = (sampleRate > 0.0) ? (static_cast<double>(numSamples) / sampleRate) : 0.0;

        if (numSamples <= 0 || monoBuffer.getNumChannels() <= 0)
        {
            return stats;
        }

        const float *samples = monoBuffer.getReadPointer(0);
        float peak = 0.f;
        int clips = 0;

        for (int i = 0; i < numSamples; ++i)
        {
            const float a = std::abs(samples[i]);
            if (a > peak) peak = a;
            if (a >= 0.999f) ++clips;
        }

        stats.peakLinear = peak;
        stats.peakDbfs = Detail::Audio::linearToDbfs(peak);
        stats.clippingSamples = clips;

        for (const auto &entry : barTimeRangesSec)
        {
            const int barNum = entry.first;
            const int startSample = jlimit(0, numSamples, static_cast<int>(std::floor(entry.second.getStart() * sampleRate)));
            const int endSample = jlimit(startSample, numSamples, static_cast<int>(std::ceil(entry.second.getEnd() * sampleRate)));
            const int count = endSample - startSample;

            BarLoudness bl;
            bl.bar = barNum;
            if (count > 0)
            {
                double sumSq = 0.0;
                for (int i = startSample; i < endSample; ++i)
                {
                    const double s = static_cast<double>(samples[i]);
                    sumSq += s * s;
                }
                bl.rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));
                bl.rmsDbfs = Detail::Audio::linearToDbfs(bl.rms);
                bl.isSilent = (bl.rms < silenceThresholdRms);
            }
            else
            {
                bl.rms = 0.f;
                bl.rmsDbfs = -100.f;
                bl.isSilent = true;
            }

            stats.bars.add(bl);
            if (bl.isSilent)
            {
                stats.silentBars.add(barNum);
            }
        }

        return stats;
    }

    AudioExportResult AudioExporter::transcodeAndAnalyzeBuffer(
        const AudioBuffer<float> &sourceBuffer,
        double sourceSampleRate,
        const File &outputFile,
        const AudioExportOptions &options,
        const Array<std::pair<int, Range<double>>> &barTimeRangesSec)
    {
        AudioExportResult result;
        if (sourceBuffer.getNumSamples() <= 0 || sourceSampleRate <= 0.0)
        {
            result.errorMessage = "source audio buffer is empty";
            return result;
        }

        const auto mono = Detail::Audio::mixToMono(sourceBuffer);
        auto resampled = Detail::Audio::resampleMono(mono, sourceSampleRate, options.targetSampleRate);

        const int maxSamples = static_cast<int>(std::ceil(options.maxDurationSeconds * options.targetSampleRate));
        if (options.maxDurationSeconds > 0.0 && resampled.getNumSamples() > maxSamples)
        {
            resampled.setSize(1, maxSamples, true, false, true);
            result.truncated = true;
        }

        outputFile.getParentDirectory().createDirectory();
        outputFile.deleteFile();

        auto format = Detail::Audio::createWriterFormat(options.format);
        std::unique_ptr<FileOutputStream> fos(outputFile.createOutputStream());
        if (fos == nullptr || !fos->openedOk())
        {
            result.errorMessage = "failed to open output file for writing: " + outputFile.getFullPathName();
            return result;
        }

        // Note: JUCE's bundled libvorbis only compiles ve_setup_44_stereo (no mono or 16 kHz tables).
        double encodeRate = options.targetSampleRate;
        int encodeChannels = 1;
        AudioBuffer<float> encodeBuffer;
        const AudioBuffer<float> *bufferToWrite = &resampled;

        if (options.format == RenderFormat::OGG)
        {
            encodeRate = jmax(44100.0, options.targetSampleRate);
            encodeChannels = 2;
            auto oggMono = Detail::Audio::resampleMono(mono, sourceSampleRate, encodeRate);
            const int maxOggSamples = static_cast<int>(std::ceil(options.maxDurationSeconds * encodeRate));
            if (options.maxDurationSeconds > 0.0 && oggMono.getNumSamples() > maxOggSamples)
            {
                oggMono.setSize(1, maxOggSamples, true, false, true);
            }
            encodeBuffer.setSize(2, oggMono.getNumSamples());
            encodeBuffer.copyFrom(0, 0, oggMono, 0, 0, oggMono.getNumSamples());
            encodeBuffer.copyFrom(1, 0, oggMono, 0, 0, oggMono.getNumSamples());
            bufferToWrite = &encodeBuffer;
        }

        const int bitsPerSample = (options.format == RenderFormat::OGG) ? 32 : 16;
        const int qualityIndex = (options.format == RenderFormat::OGG)
            ? jmax(0, format->getQualityOptions().size() - 2) : 0;
        std::unique_ptr<AudioFormatWriter> writer(
            format->createWriterFor(fos.get(), encodeRate, encodeChannels, bitsPerSample, {}, qualityIndex));

        if (writer == nullptr)
        {
            result.errorMessage = "failed to create audio writer for format";
            return result;
        }

        fos.release(); // writer now owns the stream
        if (!writer->writeFromAudioSampleBuffer(*bufferToWrite, 0, bufferToWrite->getNumSamples()))
        {
            result.errorMessage = "failed writing encoded audio data";
            return result;
        }
        writer.reset();

        result.stats = analyzeBuffer(resampled, options.targetSampleRate, barTimeRangesSec, options.silenceThresholdRms);
        result.stats.sampleRate = encodeRate;
        result.stats.numChannels = encodeChannels;
        result.stats.fileSizeBytes = outputFile.getSize();
        result.outputFile = outputFile;
        result.mimeType = getMimeType(options.format);
        result.success = true;
        return result;
    }

    AudioExportResult AudioExporter::transcodeAndAnalyzeFile(
        const File &sourceWavFile,
        const File &outputFile,
        const AudioExportOptions &options,
        const Array<std::pair<int, Range<double>>> &barTimeRangesSec)
    {
        AudioExportResult result;
        if (!sourceWavFile.existsAsFile())
        {
            result.errorMessage = "rendered source WAV file does not exist: " + sourceWavFile.getFullPathName();
            return result;
        }

        AudioFormatManager manager;
        manager.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader(manager.createReaderFor(sourceWavFile));
        if (reader == nullptr)
        {
            result.errorMessage = "failed to decode rendered WAV file";
            return result;
        }

        const int numSamples = static_cast<int>(reader->lengthInSamples);
        const int numChannels = static_cast<int>(reader->numChannels);
        if (numSamples <= 0 || numChannels <= 0)
        {
            result.errorMessage = "rendered WAV file contains no samples";
            return result;
        }

        AudioBuffer<float> buffer(numChannels, numSamples);
        if (!reader->read(&buffer, 0, numSamples, 0, true, true))
        {
            result.errorMessage = "failed to read samples from rendered WAV file";
            return result;
        }

        return transcodeAndAnalyzeBuffer(buffer, reader->sampleRate, outputFile, options, barTimeRangesSec);
    }

    Array<std::pair<int, Range<double>>> AudioExporter::buildBarTimeRanges(
        const ProjectNode &project, int startBar, int endBar, double startTimeOffsetSec)
    {
        Array<std::pair<int, Range<double>>> result;
        const auto tsMap = ContextBuilder::getTimeSignatureMap(project);
        auto &transport = project.getTransport();

        for (int b = startBar; b <= endBar; ++b)
        {
            const auto beatRange = MusicNotation::barRangeToBeats({ b, b }, tsMap);
            const double t0 = transport.findTimeAt(beatRange.getStart()) / 1000.0 - startTimeOffsetSec;
            const double t1 = transport.findTimeAt(beatRange.getEnd()) / 1000.0 - startTimeOffsetSec;
            result.add({ b, Range<double>(jmax(0.0, t0), jmax(0.0, t1)) });
        }

        return result;
    }

    bool AudioExporter::beginRenderRange(ProjectNode &project,
        float startBeat, float endBeat,
        const File &rawWavTarget,
        const AudioExportOptions &options,
        bool &outTruncated,
        float &outActualEndBeat,
        String &outError)
    {
        auto &transport = project.getTransport();
        if (transport.isRendering())
        {
            outError = "render already in progress (busy)";
            return false;
        }

        if (endBeat <= startBeat)
        {
            outError = "render end beat must be greater than start beat";
            return false;
        }

        transport.stopPlayback();

        outTruncated = false;
        float targetEnd = endBeat + jmax(0.f, options.tailPaddingBeats);

        const double startMs = transport.findTimeAt(startBeat);
        const double maxMs = options.maxDurationSeconds * 1000.0;
        if (options.maxDurationSeconds > 0.0 && (transport.findTimeAt(targetEnd) - startMs) > maxMs)
        {
            // Binary search approximate beat corresponding to maxDurationSeconds.
            float lo = startBeat;
            float hi = targetEnd;
            for (int iter = 0; iter < 24; ++iter)
            {
                const float mid = 0.5f * (lo + hi);
                if ((transport.findTimeAt(mid) - startMs) > maxMs)
                {
                    hi = mid;
                }
                else
                {
                    lo = mid;
                }
            }
            targetEnd = lo;
            outTruncated = true;
        }

        outActualEndBeat = targetEnd;
        rawWavTarget.getParentDirectory().createDirectory();
        rawWavTarget.deleteFile();

        if (!transport.startRenderRange(URL(rawWavTarget), RenderFormat::WAV, startBeat, targetEnd, 0))
        {
            outError = "no playable events found at or after render start beat";
            return false;
        }

        return true;
    }

    AudioExportResult AudioExporter::waitAndFinishRender(ProjectNode &project,
        const File &rawWavFile,
        const File &finalOutputFile,
        const AudioExportOptions &options,
        const Array<std::pair<int, Range<double>>> &barTimeRangesSec,
        std::atomic<bool> *cancelFlag,
        int maxWaitMs)
    {
        jassert(!MessageManager::getInstance()->isThisTheMessageThread());

        auto &transport = project.getTransport();
        const int64 deadline = Time::currentTimeMillis() + maxWaitMs;

        while (transport.isRendering())
        {
            if (cancelFlag != nullptr && cancelFlag->load())
            {
                MessageManager::callAsync([&transport]() { transport.stopRender(); });
                AudioExportResult cancelled;
                cancelled.errorMessage = "render cancelled";
                return cancelled;
            }
            if (Time::currentTimeMillis() > deadline)
            {
                MessageManager::callAsync([&transport]() { transport.stopRender(); });
                AudioExportResult timedOut;
                timedOut.errorMessage = "render timed out";
                return timedOut;
            }
            Thread::sleep(50);
        }

        return transcodeAndAnalyzeFile(rawWavFile, finalOutputFile, options, barTimeRangesSec);
    }
}
