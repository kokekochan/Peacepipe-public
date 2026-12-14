#include <gtest/gtest.h>

#include <peacepipe/compat.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace peacepipe::compat;

#ifndef PEACEPIPE_COMPAT_TEST_DATA_DIR
#define PEACEPIPE_COMPAT_TEST_DATA_DIR "tests/data"
#endif

namespace {

std::string readFixture(const std::string& name)
{
    const std::filesystem::path path =
        std::filesystem::path(PEACEPIPE_COMPAT_TEST_DATA_DIR) / name;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        ADD_FAILURE() << "Cannot open test fixture: " << path;
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(stream),
                       std::istreambuf_iterator<char>());
}

std::filesystem::path fixturePath(const std::string& name)
{
    return std::filesystem::path(PEACEPIPE_COMPAT_TEST_DATA_DIR) / name;
}

bool hasDiagnosticContaining(const EqDocument& document,
                             const std::string& text,
                             std::optional<Severity> severity = std::nullopt)
{
    return std::any_of(document.diagnostics.begin(), document.diagnostics.end(),
                       [&](const Diagnostic& diagnostic) {
                           return diagnostic.message.find(text) !=
                                      std::string::npos &&
                                  (!severity ||
                                   diagnostic.severity == *severity);
                       });
}

const MetadataEntry* findMetadata(const EqDocument& document,
                                  const std::string& key)
{
    const auto found =
        std::find_if(document.metadata.begin(), document.metadata.end(),
                     [&](const MetadataEntry& entry) {
                         return entry.key == key;
                     });
    return found == document.metadata.end() ? nullptr : &*found;
}

std::string makePeaceWithBands(int count, double firstGain, double lastGain)
{
    std::string text = "[General]\r\nPreAmp=-1.25\r\n[Frequencies]\r\n";
    for (int i = 1; i <= count; ++i)
        text += "Frequency" + std::to_string(i) + "=" +
                std::to_string(50 * i) + "\r\n";
    text += "[Gains]\r\nGain1=" + std::to_string(firstGain) +
            "\r\nGain" + std::to_string(count) + "=" +
            std::to_string(lastGain) + "\r\n[Qualities]\r\n";
    for (int i = 1; i <= count; ++i)
        text += "Quality" + std::to_string(i) + "=1.25\r\n";
    return text;
}

} // namespace

TEST(ApoParser, ParsesFiltersCommentsMetadataAndUnsupportedCommands)
{
    const EqDocument document = parseApo(readFixture("apo-mixed.txt"));

    EXPECT_EQ(document.sourceFormat, SourceFormat::equalizerApo);
    EXPECT_DOUBLE_EQ(document.preampDb, -6.5);
    ASSERT_EQ(document.bands.size(), 5u);
    EXPECT_FALSE(document.graphicEq.has_value());

    const EqBand& peak = document.bands[0];
    EXPECT_EQ(peak.index, 1);
    EXPECT_TRUE(peak.enabled);
    EXPECT_EQ(peak.type, FilterType::peak);
    EXPECT_DOUBLE_EQ(peak.freqHz, 100.0);
    EXPECT_DOUBLE_EQ(peak.gainDb, 14.5);
    ASSERT_TRUE(peak.q.has_value());
    EXPECT_DOUBLE_EQ(*peak.q, 1.2);
    EXPECT_FALSE(peak.bandwidthOctaves.has_value());
    EXPECT_FALSE(peak.channelMask.has_value());

    const EqBand& lowShelf = document.bands[1];
    EXPECT_EQ(lowShelf.index, 2);
    EXPECT_FALSE(lowShelf.enabled);
    EXPECT_EQ(lowShelf.type, FilterType::lowshelf);
    ASSERT_TRUE(lowShelf.bandwidthOctaves.has_value());
    EXPECT_DOUBLE_EQ(*lowShelf.bandwidthOctaves, 0.7);
    ASSERT_TRUE(lowShelf.bandwidth.has_value());
    EXPECT_DOUBLE_EQ(*lowShelf.bandwidth, 0.7);
    EXPECT_FALSE(lowShelf.q.has_value());

    EXPECT_EQ(document.bands[2].type, FilterType::highpass);
    EXPECT_EQ(document.bands[3].type, FilterType::allpass);
    EXPECT_EQ(document.bands[3].index, 4);
    EXPECT_DOUBLE_EQ(document.bands[3].gainDb, 0.0);

    const EqBand& notch = document.bands[4];
    EXPECT_EQ(notch.type, FilterType::notch);
    EXPECT_DOUBLE_EQ(notch.gainDb, -20.0); // Values beyond +/-12 dB survive.
    ASSERT_TRUE(notch.channelMask.has_value());
    EXPECT_EQ(notch.channelMask->bits, ChannelBit::L | ChannelBit::R);
    EXPECT_EQ(notch.channelMask->text, "L R");

    ASSERT_EQ(document.includes.size(), 1u);
    EXPECT_EQ(document.includes[0].line, 8u);
    EXPECT_EQ(document.includes[0].path, "base-preset.txt");

    ASSERT_NE(findMetadata(document, "Device"), nullptr);
    EXPECT_EQ(findMetadata(document, "Device")->value,
              "Synthetic Test Device");
    ASSERT_NE(findMetadata(document, "Channel"), nullptr);
    EXPECT_EQ(findMetadata(document, "Channel")->value, "L R");

    for (const char* command : {"Copy", "Delay", "VST", "Convolution"}) {
        EXPECT_TRUE(hasDiagnosticContaining(document, command,
                                            Severity::warning))
            << command;
    }
    EXPECT_GE(document.unsupported.size(), 4u);
    EXPECT_EQ(document.diagnostics.size(), 4u);
    EXPECT_FALSE(document.hasErrors());
}

TEST(ApoParser, ParsesEveryFilterTypeAndUnknownTypeWithoutDroppingIt)
{
    const std::string text =
        "Filter 1: ON PK Fc 10 Hz Gain 1 dB Q 1\n"
        "Filter 2: ON LP Fc 20 Hz Gain 2 dB Q 1\n"
        "Filter 3: ON HP Fc 30 Hz Gain 3 dB Q 1\n"
        "Filter 4: ON LS Fc 40 Hz Gain 4 dB Q 1\n"
        "Filter 5: ON HS Fc 50 Hz Gain 5 dB Q 1\n"
        "Filter 6: ON AP Fc 60 Hz Gain 6 dB Q 1\n"
        "Filter 7: ON NO Fc 70 Hz Gain 7 dB Q 1\n"
        "Filter 8: ON BP Fc 80 Hz Gain 8 dB Q 1\n"
        "Filter 9: ON ZZZ Fc 90 Hz Gain 9 dB Q 1\n";
    const EqDocument document = parseApo(text, "types.txt");

    ASSERT_EQ(document.bands.size(), 9u);
    EXPECT_EQ(document.bands[0].type, FilterType::peak);
    EXPECT_EQ(document.bands[1].type, FilterType::lowpass);
    EXPECT_EQ(document.bands[2].type, FilterType::highpass);
    EXPECT_EQ(document.bands[3].type, FilterType::lowshelf);
    EXPECT_EQ(document.bands[4].type, FilterType::highshelf);
    EXPECT_EQ(document.bands[5].type, FilterType::allpass);
    EXPECT_EQ(document.bands[6].type, FilterType::notch);
    EXPECT_EQ(document.bands[7].type, FilterType::bandpass);
    EXPECT_EQ(document.bands[8].type, FilterType::unknown);
    EXPECT_TRUE(hasDiagnosticContaining(document, "unknown filter type",
                                        Severity::error));
}

TEST(ApoParser, ParsesGraphicEqIncludeAndCrlf)
{
    const std::string text =
        "# leading comment\r\n"
        "Preamp: -2.0 dB\r\n"
        "GraphicEQ: 20 -1.0; 25 0.5; 31.5 13.75; 40 -14.0\r\n"
        "Include: child-that-is-not-read.txt\r\n"
        "Channel: R\r\n"
        "GraphicEQ: 100 1; 200 -2\r\n";
    const EqDocument document = parseApo(text, "graphic-crlf.txt");

    EXPECT_FALSE(document.hasErrors());
    EXPECT_DOUBLE_EQ(document.preampDb, -2.0);
    ASSERT_TRUE(document.graphicEq.has_value());
    ASSERT_EQ(document.graphicEq->size(), 6u);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[0].freqHz, 20.0);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[0].gainDb, -1.0);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[2].freqHz, 31.5);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[2].gainDb, 13.75);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[3].gainDb, -14.0);
    EXPECT_EQ((*document.graphicEq)[4].index, 5);
    ASSERT_TRUE((*document.graphicEq)[4].channelMask.has_value());
    EXPECT_EQ((*document.graphicEq)[4].channelMask->bits, ChannelBit::R);
    ASSERT_EQ(document.includes.size(), 1u);
    EXPECT_EQ(document.includes[0].path,
              "child-that-is-not-read.txt");
}

TEST(AutoEqParser, ParsesParametricEqAndHeadroomValues)
{
    const EqDocument document =
        parseAutoEqParametric(readFixture("autoeq-parametric.txt"));

    EXPECT_EQ(document.sourceFormat, SourceFormat::autoEqParametric);
    EXPECT_DOUBLE_EQ(document.preampDb, -7.3);
    ASSERT_EQ(document.bands.size(), 4u);
    EXPECT_EQ(document.bands[0].type, FilterType::peak);
    EXPECT_DOUBLE_EQ(document.bands[0].freqHz, 31.0);
    EXPECT_DOUBLE_EQ(document.bands[0].gainDb, 14.0);
    ASSERT_TRUE(document.bands[0].q.has_value());
    EXPECT_DOUBLE_EQ(*document.bands[0].q, 1.41);
    EXPECT_EQ(document.bands[2].type, FilterType::lowshelf);
    EXPECT_DOUBLE_EQ(document.bands[2].gainDb, 13.5);
    EXPECT_EQ(document.bands[3].type, FilterType::highshelf);
    EXPECT_FALSE(document.hasErrors());
}

TEST(AutoEqParser, ParsesGraphicEqAndAutoDetectsIt)
{
    const EqDocument explicitDocument =
        parseAutoEqGraphic(readFixture("autoeq-graphic.txt"));
    EXPECT_EQ(explicitDocument.sourceFormat, SourceFormat::autoEqGraphic);
    EXPECT_DOUBLE_EQ(explicitDocument.preampDb, -5.5);
    ASSERT_TRUE(explicitDocument.graphicEq.has_value());
    ASSERT_EQ(explicitDocument.graphicEq->size(), 4u);
    EXPECT_DOUBLE_EQ((*explicitDocument.graphicEq)[2].freqHz, 31.5);
    EXPECT_DOUBLE_EQ((*explicitDocument.graphicEq)[2].gainDb, 13.5);
    EXPECT_DOUBLE_EQ((*explicitDocument.graphicEq)[3].gainDb, -1.0);

    const EqDocument detected =
        parseAutoEq(readFixture("autoeq-graphic.txt"),
                    "GraphicEQ.txt");
    EXPECT_EQ(detected.sourceFormat, SourceFormat::autoEqGraphic);
    ASSERT_TRUE(detected.graphicEq.has_value());
    EXPECT_EQ(detected.graphicEq->size(), 4u);
}

TEST(PeaceParser, ParsesPublicRockThirteenBandPresetAndChannelBanks)
{
    const EqDocument document = parseFile(fixturePath("rock-13.peace"));

    EXPECT_EQ(document.sourceFormat, SourceFormat::peace);
    EXPECT_DOUBLE_EQ(document.preampDb, 0.0);
    ASSERT_EQ(document.bands.size(), 13u);
    ASSERT_EQ(document.channels.size(), 8u);
    EXPECT_FALSE(document.hasErrors());

    EXPECT_EQ(document.bands[0].index, 1);
    EXPECT_DOUBLE_EQ(document.bands[0].freqHz, 10.0);
    EXPECT_DOUBLE_EQ(document.bands[0].gainDb, 0.0); // Gain1 is absent.
    ASSERT_TRUE(document.bands[0].q.has_value());
    EXPECT_DOUBLE_EQ(*document.bands[0].q, 1.0);

    EXPECT_DOUBLE_EQ(document.bands[1].freqHz, 21.0);
    EXPECT_DOUBLE_EQ(document.bands[1].gainDb, 2.5);
    EXPECT_DOUBLE_EQ(document.bands[5].freqHz, 333.0);
    EXPECT_DOUBLE_EQ(document.bands[5].gainDb, -7.0);
    EXPECT_DOUBLE_EQ(document.bands[11].gainDb, 2.0);
    ASSERT_TRUE(document.bands[11].q.has_value());
    EXPECT_DOUBLE_EQ(*document.bands[11].q, 0.8);
    EXPECT_DOUBLE_EQ(document.bands[12].freqHz, 20000.0);
    EXPECT_DOUBLE_EQ(document.bands[12].gainDb, -1.0);

    // [Frequencies1]..[Frequencies8] are banks in their own right, not bands
    // appended to (or replacing) the master bank.
    for (std::size_t i = 0; i < document.channels.size(); ++i) {
        const EqChannel& channel = document.channels[i];
        EXPECT_EQ(channel.index, static_cast<int>(i + 1));
        ASSERT_EQ(channel.bands.size(), 13u);
        EXPECT_DOUBLE_EQ(channel.bands.front().freqHz, 10.0);
        EXPECT_DOUBLE_EQ(channel.bands.front().gainDb, 0.0);
        EXPECT_DOUBLE_EQ(channel.preampDb, 0.0);
        EXPECT_FALSE(channel.preampExplicit);
    }
    ASSERT_TRUE(document.channels[0].bands[0].q.has_value());
    EXPECT_DOUBLE_EQ(*document.channels[0].bands[0].q, 1.41);
    ASSERT_TRUE(document.channels[0].bands[12].q.has_value());
    EXPECT_DOUBLE_EQ(*document.channels[0].bands[12].q, 2.99);
    EXPECT_NE(findMetadata(document, "SpeakerName1"), nullptr);
}

TEST(PeaceParser, ParsesOneThirdOctaveThirtyOneBandAndPerChannelSections)
{
    const EqDocument document =
        parseFile(fixturePath("one-third-octave-31.peace"));

    EXPECT_EQ(document.sourceFormat, SourceFormat::peace);
    EXPECT_DOUBLE_EQ(document.preampDb, 0.0);
    ASSERT_EQ(document.bands.size(), 31u);
    ASSERT_EQ(document.channels.size(), 8u);
    EXPECT_FALSE(document.hasErrors());

    EXPECT_DOUBLE_EQ(document.bands.front().freqHz, 20.0);
    EXPECT_DOUBLE_EQ(document.bands.back().freqHz, 20000.0);
    for (const EqBand& band : document.bands) {
        EXPECT_DOUBLE_EQ(band.gainDb, 0.0);
        ASSERT_TRUE(band.q.has_value());
        EXPECT_DOUBLE_EQ(*band.q, 4.32);
    }

    for (const EqChannel& channel : document.channels) {
        ASSERT_EQ(channel.bands.size(), 31u);
        EXPECT_TRUE(channel.preampExplicit);
        EXPECT_DOUBLE_EQ(channel.preampDb, 0.0);
        EXPECT_DOUBLE_EQ(channel.bands[0].freqHz, 20.0);
        EXPECT_DOUBLE_EQ(channel.bands[30].freqHz, 20000.0);
        ASSERT_TRUE(channel.bands[0].q.has_value());
        EXPECT_DOUBLE_EQ(*channel.bands[0].q, 4.32);
    }
}

TEST(PeaceParser, PreservesPerChannelGainsPreampsAndSpeakerMasks)
{
    const EqDocument document =
        parsePeace(readFixture("peace-channels.peace"),
                   "peace-channels.peace");

    ASSERT_EQ(document.bands.size(), 2u);
    EXPECT_DOUBLE_EQ(document.preampDb, -2.0);
    EXPECT_DOUBLE_EQ(document.bands[0].gainDb, 0.0);
    EXPECT_DOUBLE_EQ(document.bands[1].gainDb, -3.0);

    ASSERT_EQ(document.channels.size(), 3u);
    const EqChannel& left = document.channels[0];
    EXPECT_EQ(left.index, 1);
    EXPECT_EQ(left.name, "Left");
    EXPECT_TRUE(left.preampExplicit);
    EXPECT_DOUBLE_EQ(left.preampDb, -13.5);
    ASSERT_TRUE(left.channelMask.has_value());
    EXPECT_EQ(left.channelMask->bits, ChannelBit::L);
    ASSERT_EQ(left.bands.size(), 2u);
    EXPECT_DOUBLE_EQ(left.bands[0].freqHz, 120.0);
    EXPECT_DOUBLE_EQ(left.bands[0].gainDb, 16.5);
    EXPECT_DOUBLE_EQ(left.bands[1].gainDb, 0.0);
    ASSERT_TRUE(left.bands[0].q.has_value());
    EXPECT_DOUBLE_EQ(*left.bands[0].q, 0.9);
    ASSERT_TRUE(left.bands[0].channelMask.has_value());
    EXPECT_EQ(left.bands[0].channelMask->bits, ChannelBit::L);

    const EqChannel& right = document.channels[1];
    EXPECT_EQ(right.name, "Right");
    EXPECT_TRUE(right.preampExplicit);
    EXPECT_DOUBLE_EQ(right.preampDb, 14.0);
    ASSERT_TRUE(right.channelMask.has_value());
    EXPECT_EQ(right.channelMask->bits, ChannelBit::R);
    EXPECT_DOUBLE_EQ(right.bands[0].gainDb, 0.0);
    EXPECT_DOUBLE_EQ(right.bands[1].gainDb, -14.5);

    const EqChannel& inherited = document.channels[2];
    EXPECT_EQ(inherited.index, 3);
    EXPECT_FALSE(inherited.preampExplicit);
    EXPECT_DOUBLE_EQ(inherited.preampDb, -2.0);
    ASSERT_EQ(inherited.bands.size(), 1u);
    EXPECT_DOUBLE_EQ(inherited.bands[0].freqHz, 500.0);
    EXPECT_DOUBLE_EQ(inherited.bands[0].gainDb, 0.0);
    EXPECT_FALSE(inherited.bands[0].q.has_value());
    EXPECT_FALSE(document.hasErrors());
}

TEST(PeaceParser, SupportsArbitraryBandCountsWithoutClamping)
{
    for (int count : {5, 11, 13, 19, 31}) {
        const EqDocument document = parsePeace(
            makePeaceWithBands(count, 13.25, -14.5), "synthetic.peace");
        ASSERT_EQ(document.bands.size(), static_cast<std::size_t>(count))
            << "band count " << count;
        EXPECT_DOUBLE_EQ(document.preampDb, -1.25);
        EXPECT_EQ(document.bands.front().index, 1);
        EXPECT_DOUBLE_EQ(document.bands.front().gainDb, 13.25);
        EXPECT_DOUBLE_EQ(document.bands.back().index, count);
        EXPECT_DOUBLE_EQ(document.bands.back().gainDb, -14.5);
        for (const EqBand& band : document.bands) {
            ASSERT_TRUE(band.q.has_value());
            EXPECT_DOUBLE_EQ(*band.q, 1.25);
        }
    }
}

TEST(PeaceParser, ParsesGraphicEqMode)
{
    const std::string text =
        "[General]\n"
        "PreAmp=-1\n"
        "GraphicEQ=1\n"
        "[Frequencies]\n"
        "Frequency1=20\n"
        "Frequency2=25\n"
        "[Gains]\n"
        "Gain1=1.5\n"
        "Gain2=-14\n";
    const EqDocument document = parsePeace(text, "graphic.peace");

    ASSERT_EQ(document.bands.size(), 2u);
    ASSERT_TRUE(document.graphicEq.has_value());
    ASSERT_EQ(document.graphicEq->size(), 2u);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[0].freqHz, 20.0);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[0].gainDb, 1.5);
    EXPECT_DOUBLE_EQ((*document.graphicEq)[1].gainDb, -14.0);
}

TEST(PeaceParser, ReportsMalformedInputWithLineNumbersAndKeepsGoing)
{
    const EqDocument document =
        parsePeace(readFixture("malformed.peace"), "malformed.peace");

    EXPECT_TRUE(document.hasErrors());
    ASSERT_FALSE(document.bands.empty());
    EXPECT_DOUBLE_EQ(document.bands[0].freqHz, 100.0);
    EXPECT_TRUE(hasDiagnosticContaining(document, "before any section",
                                        Severity::error));
    EXPECT_TRUE(hasDiagnosticContaining(document, "Malformed INI section",
                                        Severity::error));
    EXPECT_TRUE(hasDiagnosticContaining(document, "Invalid Gain value",
                                        Severity::error));
    EXPECT_TRUE(hasDiagnosticContaining(document, "expected key=value",
                                        Severity::error));
    EXPECT_GE(document.unsupported.size(), 3u);
    EXPECT_NE(findMetadata(document, "Gain1"), nullptr);
}

TEST(ApoParser, ReportsMalformedInputWithoutThrowingOrDroppingGoodBands)
{
    const EqDocument document =
        parseApo(readFixture("malformed-apo.txt"),
                 "malformed-apo.txt");

    EXPECT_TRUE(document.hasErrors());
    ASSERT_EQ(document.bands.size(), 2u);
    EXPECT_EQ(document.bands[0].type, FilterType::unknown);
    EXPECT_EQ(document.bands[0].index, 1);
    EXPECT_EQ(document.bands[1].type, FilterType::peak);
    EXPECT_DOUBLE_EQ(document.bands[1].freqHz, 100.0);
    EXPECT_TRUE(hasDiagnosticContaining(document, "Malformed Preamp",
                                        Severity::error));
    EXPECT_TRUE(hasDiagnosticContaining(document, "unknown filter type",
                                        Severity::error));
    EXPECT_TRUE(hasDiagnosticContaining(document, "Malformed GraphicEQ band",
                                        Severity::error));

    bool foundLineTwo = false;
    for (const Diagnostic& diagnostic : document.diagnostics) {
        if (diagnostic.line == 2 && diagnostic.severity == Severity::error)
            foundLineTwo = true;
    }
    EXPECT_TRUE(foundLineTwo);
}

TEST(Parser, DetectsFormatsAndReportsMissingFiles)
{
    const std::string peace =
        "[General]\nPreAmp=2\n[Frequencies]\nFrequency1=100\n";
    EXPECT_EQ(detectSourceFormat(peace, "preset.peace"),
              SourceFormat::peace);

    const EqDocument missing = parseFile(fixturePath("does-not-exist.peace"));
    EXPECT_TRUE(missing.hasErrors());
    EXPECT_TRUE(hasDiagnosticContaining(missing, "Unable to open",
                                        Severity::error));
}

TEST(Parser, AutoDetectsApoAndAutoEqFromContentHints)
{
    const EqDocument apo =
        parseAuto(readFixture("apo-mixed.txt"), "apo-mixed.txt");
    EXPECT_EQ(apo.sourceFormat, SourceFormat::equalizerApo);

    const EqDocument autoEq =
        parseAuto(readFixture("autoeq-parametric.txt"),
                  "autoeq-parametric.txt");
    EXPECT_EQ(autoEq.sourceFormat, SourceFormat::autoEqParametric);
}

