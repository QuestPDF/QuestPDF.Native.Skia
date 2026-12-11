/*
 * Copyright 2026 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "modules/skresources/include/SkResources.h"
#include "modules/svg/include/SkSVGDOM.h"
#include "src/utils/SkOSPath.h"
#include "tests/Test.h"
#include "tools/Resources.h"

#include <string>

// An SVG can come from an untrusted source, and its image references are file paths. They must
// never read a file outside of the directory given to FileResourceProvider.

DEF_TEST(Svg_Image_FileProviderStaysInsideBaseDir, r) {
    const SkString baseDir = GetResourcePath("images");

    const auto provider = skresources::FileResourceProvider::Make(baseDir);
    if (!provider) {
        return;  // resources are not available
    }

    // The file used for the escape attempts must exist, otherwise the checks below prove nothing.
    const SkString outsideFile = SkOSPath::Join(baseDir.c_str(), "../fonts/Em.ttf");
    REPORTER_ASSERT(r, SkData::MakeFromFileName(outsideFile.c_str()));

    static constexpr struct {
        const char* path;
        const char* name;
        bool        expectLoaded;
    } kCases[] = {
        // inside of the base directory
        { "",          "color_wheel.png",             true  },
        { "",          "./color_wheel.png",           true  },
        { ".",         "color_wheel.png",             true  },
        { "",          "/color_wheel.png",            true  },
        { nullptr,     "color_wheel.png",             true  },

        // outside of the base directory
        { "",          "../fonts/Em.ttf",             false },
        { "..",        "fonts/Em.ttf",                false },
        { "../fonts",  "Em.ttf",                      false },
        { "",          "./../fonts/Em.ttf",           false },
        { "",          "sub/../../fonts/Em.ttf",      false },
        { "",          "..\\fonts\\Em.ttf",           false },

        // any ".." is refused, even when the path stays inside of the base directory
        { "",          "../images/color_wheel.png",   false },
        { "",          "sub/../color_wheel.png",      false },
        { "sub/..",    "color_wheel.png",             false },

        // nothing to load
        { "",          "",                            false },
        { "",          "does_not_exist.png",          false },
    };

    for (const auto& c : kCases) {
        const bool loaded = provider->load(c.path, c.name) != nullptr;
        REPORTER_ASSERT(r, loaded == c.expectLoaded,
                        "path: '%s', name: '%s', loaded: %d",
                        c.path ? c.path : "(null)", c.name ? c.name : "(null)", loaded);
    }
}

DEF_TEST(Svg_Image_HrefCannotLeaveBaseDir, r) {
    const auto fileProvider = skresources::FileResourceProvider::Make(
            GetResourcePath("images"), skresources::ImageDecodeStrategy::kPreDecode);

    if (!fileProvider || !fileProvider->load("", "mandrill_128.png")) {
        return;  // resources are not available
    }

    const auto provider = skresources::DataURIResourceProviderProxy::Make(
            fileProvider, skresources::ImageDecodeStrategy::kPreDecode);

    const auto drawsAnything = [&](const char* element) {
        const std::string svgText =
                std::string("<svg xmlns='http://www.w3.org/2000/svg' "
                            "xmlns:xlink='http://www.w3.org/1999/xlink' "
                            "width='64' height='64'>") + element + "</svg>";

        auto stream = SkMemoryStream::MakeDirect(svgText.c_str(), svgText.size());
        auto dom = SkSVGDOM::Builder().setResourceProvider(provider).make(*stream);
        REPORTER_ASSERT(r, dom);
        if (!dom) {
            return false;
        }
        dom->setContainerSize({64, 64});

        SkBitmap bitmap;
        bitmap.allocN32Pixels(64, 64);
        bitmap.eraseColor(SK_ColorTRANSPARENT);
        SkCanvas canvas(bitmap);
        dom->render(&canvas);

        for (int y = 0; y < bitmap.height(); y++) {
            for (int x = 0; x < bitmap.width(); x++) {
                if (bitmap.getColor(x, y) != SK_ColorTRANSPARENT) {
                    return true;
                }
            }
        }
        return false;
    };

    // inside of the base directory
    REPORTER_ASSERT(r, drawsAnything("<image width='64' height='64' href='mandrill_128.png'/>"));
    REPORTER_ASSERT(r, drawsAnything("<image width='64' height='64' xlink:href='mandrill_128.png'/>"));

    // outside of the base directory: the images folder is entered again through its parent
    REPORTER_ASSERT(r, !drawsAnything(
            "<image width='64' height='64' href='../images/mandrill_128.png'/>"));
    REPORTER_ASSERT(r, !drawsAnything(
            "<image width='64' height='64' xlink:href='../images/mandrill_128.png'/>"));
    REPORTER_ASSERT(r, !drawsAnything(
            "<image width='64' height='64' href='sub/../../images/mandrill_128.png'/>"));

    // The same rule applies to images loaded by filters. The rectangle has no fill, so the image
    // is the only thing that can end up on the canvas.
    REPORTER_ASSERT(r, drawsAnything(
            "<filter id='f' x='0' y='0' width='1' height='1'>"
            "<feImage href='mandrill_128.png'/></filter>"
            "<rect width='64' height='64' fill='none' filter='url(#f)'/>"));
    REPORTER_ASSERT(r, !drawsAnything(
            "<filter id='f' x='0' y='0' width='1' height='1'>"
            "<feImage href='../images/mandrill_128.png'/></filter>"
            "<rect width='64' height='64' fill='none' filter='url(#f)'/>"));
}
