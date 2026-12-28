/*
 * Copyright 2026 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "modules/svg/include/SkSVGDOM.h"
#include "tests/Test.h"
#include "tools/ToolUtils.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

// QuestPDF: tests of sharing one SkSVGDOM between threads, and of the reference loops.

namespace {

constexpr int kSize = 100;

sk_sp<SkSVGDOM> parse(const std::string& content) {
    const std::string svg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100%\" height=\"100%\">" + content +
            "</svg>";
    auto stream = SkMemoryStream::MakeCopy(svg.data(), svg.size());
    return SkSVGDOM::Builder().make(*stream);
}

SkBitmap draw(const SkSVGDOM& dom, int size = kSize) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(size, size);
    bitmap.eraseColor(SK_ColorWHITE);
    SkCanvas canvas(bitmap);
    dom.render(&canvas, SkSize::Make(size, size));
    return bitmap;
}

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
    };

    for (const char* loop : loops) {
        const auto dom = parse(std::string(loop) +
                               "<rect x=\"50\" width=\"50\" height=\"100\" fill=\"red\"/>");
        REPORTER_ASSERT(r, dom && draw(*dom).getColor(75, 50) == SK_ColorRED, "%s", loop);
    }
}
