/*
 * Copyright 2026 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "include/utils/SkNoDrawCanvas.h"
#include "modules/skresources/include/SkResources.h"
#include "modules/svg/include/SkSVGDOM.h"
#include "tests/Test.h"
#include "tools/ToolUtils.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

// QuestPDF: tests of sharing one SkSVGDOM between threads, and of the drawing limits.

namespace {

constexpr int kSize = 100;

std::string repeat(const std::string& text, int count) {
    std::string result;
    for (int i = 0; i < count; ++i) {
        result += text;
    }
    return result;
}

// Creates 'count' elements, each one refers to the next one. Replaces %d with own id, and %n with
// the id of the next element.
std::string chain(const std::string& element, int count) {
    std::string result;
    for (int i = 0; i < count; ++i) {
        for (size_t start = 0;;) {
            const size_t end = element.find('%', start);
            result += element.substr(start, end - start);
            if (end == std::string::npos) {
                break;
            }
            result += std::to_string(element[end + 1] == 'n' ? i + 1 : i);
            start = end + 2;
        }
    }
    return result;
}

sk_sp<SkSVGDOM> parse(const std::string& content,
                      sk_sp<skresources::ResourceProvider> resources = nullptr) {
    const std::string svg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100%\" height=\"100%\">" + content +
            "</svg>";
    auto stream = SkMemoryStream::MakeCopy(svg.data(), svg.size());
    return SkSVGDOM::Builder().setResourceProvider(std::move(resources)).make(*stream);
}

// Returns an empty bitmap when a limit is exceeded.
SkBitmap draw(const SkSVGDOM& dom, int size = kSize) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(size, size);
    bitmap.eraseColor(SK_ColorWHITE);
    SkCanvas canvas(bitmap);
    return dom.render(&canvas, SkSize::Make(size, size)) ? bitmap : SkBitmap();
}

bool isDrawnRed(const sk_sp<SkSVGDOM>& dom, int x = 50, int y = 50) {
    const SkBitmap bitmap = dom ? draw(*dom) : SkBitmap();
    return !bitmap.empty() && bitmap.getColor(x, y) == SK_ColorRED;
}

const char kRedRect[] = "<rect width=\"100\" height=\"100\" fill=\"red\"/>";

}  // namespace

DEF_TEST(Svg_Drawing_SharedBetweenThreads, r) {
    const auto dom = parse(R"svg(
        <defs>
            <linearGradient id="stops">
                <stop offset="0" stop-color="red"/><stop offset="1" stop-color="blue"/>
            </linearGradient>
            <linearGradient id="gradient" href="#stops"/>
            <pattern id="base" width="10" height="10" patternUnits="userSpaceOnUse">
                <circle cx="5" cy="5" r="4" fill="green"/>
            </pattern>
            <pattern id="pattern" href="#base"/>
            <clipPath id="clip"><circle cx="75" cy="25" r="20"/></clipPath>
            <mask id="mask"><rect width="100" height="100" fill="url(#gradient)"/></mask>
            <filter id="filter"><feGaussianBlur stdDeviation="2"/></filter>
            <polygon id="polygon" points="50,50 90,90 50,90 90,50 70,40"/>
        </defs>
        <rect width="40%" height="40%" fill="url(#gradient)"/>
        <rect x="50" width="50" height="50" fill="url(#pattern)" clip-path="url(#clip)"/>
        <rect y="50" width="50" height="50" mask="url(#mask)"/>
        <use href="#polygon" fill="orange" fill-rule="evenodd"/>
        <use href="#polygon" fill="purple" opacity="0.5" filter="url(#filter)"/>
    )svg");
    REPORTER_ASSERT(r, dom);

    // different sizes, because the SVG has a relative size
    const SkBitmap expected[] = {draw(*dom, kSize), draw(*dom, kSize * 2)};

    std::atomic<int> differences = 0;
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 8; ++thread) {
        threads.emplace_back([&, thread] {
            const int variant = thread % 2;
            for (int i = 0; i < 50; ++i) {
                if (!ToolUtils::equal_pixels(draw(*dom, kSize * (variant + 1)),
                                             expected[variant])) {
                    ++differences;
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    REPORTER_ASSERT(r, differences == 0, "%d", differences.load());
    REPORTER_ASSERT(r, ToolUtils::equal_pixels(draw(*dom), expected[0]));
}

// References which form a loop are skipped, and other elements are not affected.
DEF_TEST(Svg_Drawing_ReferenceLoop, r) {
    const char* loops[] = {
        "<g id=\"a\"><use href=\"#a\"/></g>",
        "<g id=\"a\"><use href=\"#b\"/></g><g id=\"b\"><use href=\"#a\"/></g>",
        "<mask id=\"a\"><rect width=\"9\" height=\"9\" mask=\"url(#a)\"/></mask>"
        "<rect width=\"9\" height=\"9\" mask=\"url(#a)\"/>",
        "<clipPath id=\"a\"><rect width=\"9\" height=\"9\" clip-path=\"url(#a)\"/></clipPath>"
        "<rect width=\"9\" height=\"9\" clip-path=\"url(#a)\"/>",
        "<linearGradient id=\"a\" href=\"#b\"/><linearGradient id=\"b\" href=\"#a\"/>"
        "<rect width=\"9\" height=\"9\" fill=\"url(#a)\"/>",
        "<pattern id=\"a\" href=\"#b\"/><pattern id=\"b\" href=\"#b\"/>"
        "<rect width=\"9\" height=\"9\" fill=\"url(#a)\"/>",
    };

    for (const char* loop : loops) {
        const auto dom = parse(std::string(loop) +
                               "<rect x=\"50\" width=\"50\" height=\"100\" fill=\"red\"/>");
        REPORTER_ASSERT(r, isDrawnRed(dom, 75, 50), "%s", loop);
    }
}

DEF_TEST(Svg_Drawing_NestingLimit, r) {
    // the limit includes the <svg> and <rect> elements
    REPORTER_ASSERT(r, isDrawnRed(parse(repeat("<g>", 254) + kRedRect + repeat("</g>", 254))));

    for (int count : {255, 100'000}) {
        REPORTER_ASSERT(r, !parse(repeat("<g>", count) + kRedRect + repeat("</g>", count)));
        REPORTER_ASSERT(r, !parse("<text>" + repeat("<tspan>", count) + "a" +
                                  repeat("</tspan>", count) + "</text>"));
    }
}

// A small file can describe a drawing which needs hours, a lot of memory, or a very large stack.
// Documents which are only large or slow are drawn.
DEF_TEST(Svg_Drawing_Limits, r) {
    const std::string full = "width=\"100\" height=\"100\"";
    const std::string units = full + " patternUnits=\"userSpaceOnUse\"";
    const auto nested = [](const std::string& tag, int count, const std::string& content) {
        return repeat("<" + tag + ">", count) + content +
               repeat("</" + tag.substr(0, tag.find(' ')) + ">", count);
    };
    // Draws the content 8^levels times.
    const auto multiplied = [](const std::string& content, int levels) {
        return "<defs><g id=\"m0\">" + content + "</g>" +
               chain("<g id=\"m%n\">" + repeat("<use href=\"#m%d\"/>", 8) + "</g>", levels) +
               "</defs><use href=\"#m" + std::to_string(levels) + "\"/>";
    };
    const auto filter = [&](const std::string& effects) {
        return "<filter id=\"a\" x=\"0\" y=\"0\" width=\"1\" height=\"1\">" + effects +
               "</filter><rect " + full + " fill=\"red\" filter=\"url(#a)\"/>";
    };

    const std::string gradient =
            "<linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"blue\"/>"
            "<stop offset=\"1\" stop-color=\"green\"/></linearGradient>";
    const std::string pattern =
            "<pattern id=\"p\" width=\"8\" height=\"8\" patternUnits=\"userSpaceOnUse\">"
            "<path d=\"M0 0L8 8\" stroke=\"blue\"/></pattern>";
    const std::string mask =
            "<mask id=\"m\" maskUnits=\"userSpaceOnUse\" x=\"0\" y=\"0\" " + full + ">"
            "<rect " + full + " fill=\"white\"/></mask>";
    const std::string shadow =
            "<filter id=\"s\"><feGaussianBlur in=\"SourceAlpha\" stdDeviation=\"1\"/>"
            "<feOffset dx=\"1\" dy=\"1\" result=\"o\"/><feMerge><feMergeNode in=\"o\"/>"
            "<feMergeNode in=\"SourceGraphic\"/></feMerge></filter>";
    const std::string noise =
            "<filter id=\"n\"><feTurbulence baseFrequency=\".1\" numOctaves=\"1000000\"/></filter>";
    std::string clip = "<clipPath id=\"c\"><path d=\"M0 0";
    for (int i = 0; i < 400; ++i) {
        clip += "L" + std::to_string(i % 2 * 100) + " " + std::to_string(i / 4);
    }
    clip += "\"/></clipPath>";

    const std::string fullRect = "<rect " + full + "/>";
    const auto fullRects = [&](const std::string& attribute, int count) {
        return repeat("<rect " + full + " " + attribute + "/>", count);
    };

    const struct { const char* fName; std::string fContent; } accepted[] = {
        {"chain of references",
         chain("<g id=\"a%d\"><use href=\"#a%n\"/></g>", 50) + "<rect id=\"a50\" " + full +
         " fill=\"red\"/>"},
        {"repeated references",
         "<g id=\"a10\"><rect width=\"9\" height=\"9\"/></g>" +
         chain("<g id=\"b%d\">" + repeat("<use href=\"#a10\"/>", 10) + "</g>", 1000) + kRedRect},
        {"nested opacity", nested("g opacity=\".9\"", 10, kRedRect) + kRedRect},
        {"many effects", filter(repeat("<feOffset dx=\"0\"/>", 100))},
        {"many dashes",
         "<path d=\"M0 0H100\" stroke=\"blue\" stroke-dasharray=\".01\"/>" +
         std::string(kRedRect)},
        {"dashes of zero length",
         "<g stroke=\"blue\" stroke-dasharray=\"0\"><path d=\"M0 0H100\"/>"
         "<text y=\"50\">text</text></g>" + std::string(kRedRect)},

        // Heavy, but not multiplied by anything.
        {"many small shapes drawn by references",
         multiplied("<rect width=\"1\" height=\"1\"/>", 5) + kRedRect},
        {"many large shapes", gradient + fullRects("fill=\"url(#g)\"", 2'000) + kRedRect},
        {"many large patterns", pattern + fullRects("fill=\"url(#p)\"", 2'000) + kRedRect},
        {"many clip paths",
         clip + repeat("<g clip-path=\"url(#c)\">" + fullRect + "</g>", 250) + kRedRect},
        {"nested clip paths",
         clip + nested("g clip-path=\"url(#c)\"", 250, fullRect) + kRedRect},
        {"large masks", mask + fullRects("mask=\"url(#m)\"", 300) + kRedRect},
        {"large shadows", shadow + fullRects("filter=\"url(#s)\"", 30) + kRedRect},
        {"many small shadows",
         shadow + repeat("<rect width=\"10\" height=\"5\" filter=\"url(#s)\"/>", 2'000) +
         kRedRect},
        {"noise", noise + fullRects("filter=\"url(#n)\"", 4) + kRedRect},
    };
    for (const auto& test : accepted) {
        REPORTER_ASSERT(r, isDrawnRed(parse(test.fContent)), "%s", test.fName);
    }

    const std::string tenUses = repeat("<use href=\"#a%n\"/>", 10);
    const struct { const char* fName; std::string fContent; } refused[] = {
        // the stack
        {"chain of groups",
         chain("<g id=\"a%d\"><use href=\"#a%n\"/></g>", 2'000) + "<use href=\"#a0\"/>"},
        {"chain of masks",
         chain("<mask id=\"a%d\"><rect " + full + " mask=\"url(#a%n)\"/></mask>", 2'000) +
         "<rect " + full + " mask=\"url(#a0)\"/>"},
        {"chain of clip paths",
         chain("<clipPath id=\"a%d\"><rect " + full + " clip-path=\"url(#a%n)\"/></clipPath>",
               2'000) + "<rect " + full + " clip-path=\"url(#a0)\"/>"},
        {"chain of patterns",
         chain("<pattern id=\"a%d\" " + units + "><rect " + full +
               " fill=\"url(#a%n)\"/></pattern>", 2'000) +
         "<rect " + full + " fill=\"url(#a0)\"/>"},
        {"chain of gradients",
         chain("<linearGradient id=\"a%d\" href=\"#a%n\"/>", 2'000) +
         "<rect " + full + " fill=\"url(#a0)\"/>"},
        {"many effects", filter(repeat("<feOffset dx=\"0\"/>", 101))},

        // open layers
        {"nested opacity", nested("g opacity=\".9\"", 100, kRedRect)},

        // work
        {"repeated references",
         chain("<g id=\"a%d\">" + tenUses + "</g>", 12) +
         "<g id=\"a12\"><rect width=\"9\" height=\"9\"/></g>"},
        {"repeated references in a clip path",
         chain("<g id=\"a%d\">" + tenUses + "</g>", 12) +
         "<rect id=\"a12\" width=\"9\" height=\"9\"/><clipPath id=\"c\"><use href=\"#a0\"/>"
         "</clipPath><rect " + full + " clip-path=\"url(#c)\"/>"},
        {"repeated references in a pattern",
         chain("<pattern id=\"a%d\" " + units + ">" +
               repeat("<rect " + full + " fill=\"url(#a%n)\"/>", 20) + "</pattern>", 8) +
         "<rect " + full + " fill=\"url(#a0)\"/>"},
        {"many dashes",
         "<path d=\"M0 0H100\" stroke=\"red\" stroke-dasharray=\".000001\"/>"},
        {"scaled dashes",
         "<path d=\"M0 0H100000\" stroke=\"red\" stroke-dasharray=\".001\" "
         "transform=\"scale(.001)\"/>"},
        {"dashed text",
         "<text y=\"50\" stroke=\"red\" stroke-dasharray=\".000001\">" + repeat("text ", 100) +
         "</text>"},

        // large shapes and layers
        {"large shapes drawn by references", multiplied(fullRect, 7)},
        {"large gradients drawn by references",
         gradient + multiplied("<rect " + full + " fill=\"url(#g)\"/>", 5)},
        {"large patterns drawn by references",
         pattern + multiplied("<rect " + full + " fill=\"url(#p)\"/>", 5)},
        {"large layers drawn by references",
         multiplied("<g opacity=\".5\">" + repeat("<rect width=\"1\" height=\"1\"/>", 2) + "</g>",
                    5)},

        // masks and filters
        {"large masks drawn by references",
         mask + multiplied("<rect " + full + " mask=\"url(#m)\"/>", 3)},
        {"large shadows", shadow + fullRects("filter=\"url(#s)\"", 80)},
        {"noise", noise + fullRects("filter=\"url(#n)\"", 5)},
        {"repeated effects",
         filter(chain("<feBlend in=\"r%d\" in2=\"r%d\" result=\"r%n\"/>", 60))},
        {"repeated effects outside of the canvas",
         "<g transform=\"translate(5000)\">" +
         filter(chain("<feBlend in=\"r%d\" in2=\"r%d\" result=\"r%n\"/>", 60)) + "</g>"},
    };
    for (const auto& test : refused) {
        const auto dom = parse(test.fContent);
        REPORTER_ASSERT(r, dom && draw(*dom).empty(), "%s", test.fName);
    }

    // The state is not kept: a refused drawing does not affect the next ones.
    REPORTER_ASSERT(r, isDrawnRed(parse(kRedRect)));
}

DEF_TEST(Svg_Drawing_ImageLimits, r) {
    class TestAsset final : public skresources::ImageAsset {
    public:
        explicit TestAsset(sk_sp<SkImage> image) : fImage(std::move(image)) {}
        bool isMultiFrame() override { return false; }
        FrameData getFrameData(float) override { return {fImage, SkSamplingOptions()}; }

    private:
        const sk_sp<SkImage> fImage;
    };

    class TestProvider final : public skresources::ResourceProvider {
    public:
        // Images have 60 megapixels, but are never drawn.
        sk_sp<skresources::ImageAsset> loadImageAsset(const char[], const char[],
                                                      const char[]) const override {
            fLoadedImages++;
            SkPictureRecorder recorder;
            recorder.beginRecording(1, 1)->drawColor(SK_ColorRED);
            return sk_make_sp<TestAsset>(SkImages::DeferredFromPicture(
                    recorder.finishRecordingAsPicture(), SkISize::Make(10'000, 6'000), nullptr,
                    nullptr, SkImages::BitDepth::kU8, SkColorSpace::MakeSRGB()));
        }

        mutable int fLoadedImages = 0;
    };

    const auto image = [](const char* name) {
        return "<image width=\"9\" height=\"9\" href=\"" + std::string(name) + "\"/>";
    };
    const struct { std::string fContent; bool fExpectDrawn; int fExpectLoaded; } tests[] = {
        {repeat(image("a.png"), 100), true, 1},
        {repeat(image("a.png") + image("b.png"), 100), true, 2},
        {image("a.png") + image("b.png") + repeat(image("c.png"), 100), false, 3},
        {"<g id=\"a0\">" + image("a.png") + "</g>" +
         chain("<g id=\"a%n\">" + repeat("<use href=\"#a%d\"/>", 8) + "</g>", 4), false, 1},
    };

    for (const auto& test : tests) {
        const auto provider = sk_make_sp<TestProvider>();
        REPORTER_ASSERT(r, provider->loadImageAsset("", "", "")->getFrameData(0).image);
        provider->fLoadedImages = 0;

        const auto dom = parse(test.fContent, provider);
        SkNoDrawCanvas canvas(kSize, kSize);
        REPORTER_ASSERT(r, dom && dom->render(&canvas, {kSize, kSize}) == test.fExpectDrawn,
                        "images: %d", test.fExpectLoaded);
        REPORTER_ASSERT(r, provider->fLoadedImages == test.fExpectLoaded,
                        "%d", provider->fLoadedImages);
    }
}

// Children of a clip path are combined in pairs.
DEF_TEST(Svg_Drawing_ClipPathChildren, r) {
    for (int count = 0; count <= 9; ++count) {
        std::string children;
        for (int i = 0; i < count; ++i) {
            children += "<rect x=\"" + std::to_string(i * 10) + "\" width=\"11\" height=\"100\"/>";
        }
        const auto dom = parse("<clipPath id=\"a\">" + children + "</clipPath>"
                               "<g clip-path=\"url(#a)\">" + kRedRect + "</g>");
        REPORTER_ASSERT(r, dom);
        const SkBitmap bitmap = dom ? draw(*dom) : SkBitmap();
        for (int i = 0; i < 10 && !bitmap.empty(); ++i) {
            REPORTER_ASSERT(r, bitmap.getColor(i * 10 + 5, 50) ==
                               (i < count ? SK_ColorRED : SK_ColorWHITE), "%d %d", count, i);
        }
    }

    // the fill rule of a single child
    for (const bool evenOdd : {false, true}) {
        const auto dom = parse("<clipPath id=\"a\"><path d=\"M0 0H99V99H0ZM30 30H70V70H30Z\" "
                               "clip-rule=\"" + std::string(evenOdd ? "evenodd" : "nonzero") +
                               "\"/></clipPath><g clip-path=\"url(#a)\">" + kRedRect + "</g>");
        REPORTER_ASSERT(r, isDrawnRed(dom, 10, 10));
        REPORTER_ASSERT(r, isDrawnRed(dom, 50, 50) == !evenOdd);
    }
}
