/*
 * Copyright 2020 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */
#include "tests/Test.h"

#ifdef SK_SUPPORT_PDF

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkDocument.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "include/core/SkTypeface.h"
#include "include/docs/SkPDFDocument.h"
#include "include/docs/SkPDFJpegHelpers.h"
#include "src/pdf/SkPDFUtils.h"
#include "tools/fonts/FontToolUtils.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

using PDFTag = SkPDF::StructureElementNode;

// Test building a tagged PDF containing a table.
// Add this to args.gn to output the PDF to a file:
//   extra_cflags = [ "-DSK_PDF_TEST_TAGS_OUTPUT_PATH=\"/tmp/table.pdf\"" ]
DEF_TEST(SkPDF_tagged_table, r) {
    REQUIRE_PDF_DOCUMENT(SkPDF_tagged, r);
#ifdef SK_PDF_TEST_TAGS_OUTPUT_PATH
    SkFILEWStream outputStream(SK_PDF_TEST_TAGS_OUTPUT_PATH);
#else
    SkDynamicMemoryWStream outputStream;
#endif

    SkSize pageSize = SkSize::Make(612, 792);  // U.S. Letter

    SkPDF::Metadata metadata;
    metadata.fTitle = "Example Tagged Table PDF";
    metadata.fCreator = "Skia";
    SkPDF::DateTime now;
    SkPDFUtils::GetDateTime(&now);
    metadata.fCreation = now;
    metadata.fModified = now;
    metadata.jpegDecoder = SkPDF::JPEG::Decode;
    metadata.jpegEncoder = SkPDF::JPEG::Encode;

    constexpr int kRowCount = 5;
    constexpr int kColCount = 4;
    constexpr std::array<const char*, kRowCount * kColCount> cellData = {
            "Car Make and Model",   "Engine",   "City MPG", "Highway MPG",
            "Mitsubishi Mirage ES", "Gas",      "28",       "47",
            "Toyota Prius Three",   "Hybrid",   "43",       "59",
            "Nissan Leaf SL",       "Electric", "N/A",      nullptr,
            "Tesla Model 3",        nullptr,    "N/A",      nullptr};

    // The document tag.
    auto root = std::make_unique<PDFTag>();
    root->fNodeId = 1;
    root->fTypeString = "Document";
    root->fLang = "en-US";

    // Heading.
    auto h1 = std::make_unique<PDFTag>();
    h1->fNodeId = 2;
    h1->fTypeString = "H1";
    h1->fAlt = "Tagged PDF Table Alt Text";
    root->fChildVector.push_back(std::move(h1));

    // Table.
    auto table = std::make_unique<PDFTag>();
    table->fNodeId = 3;
    table->fTypeString = "Table";
    auto& rows = table->fChildVector;
    table->fAttributes.appendFloatArray("Layout", "BBox", {72, 72, 360, 360});
    table->fAttributes.appendTextString("Table", "Summary", "Fuel efficiency");

    for (int rowIndex = 0; rowIndex < kRowCount; rowIndex++) {
        auto row = std::make_unique<PDFTag>();
        row->fNodeId = 4 + rowIndex;
        row->fTypeString = "TR";
        auto& cells = row->fChildVector;
        for (int colIndex = 0; colIndex < kColCount; colIndex++) {
            auto cell = std::make_unique<PDFTag>();
            int cellIndex = rowIndex * kColCount + colIndex;
            cell->fNodeId = 10 + cellIndex;
            if (!cellData[cellIndex]) {
                cell->fTypeString = "NonStruct";
            } else if (rowIndex == 0 || colIndex == 0) {
                cell->fTypeString = "TH";
                cell->fAttributes.appendTextString("Table", "Short", SkString("Car"));
            } else {
                cell->fTypeString = "TD";
                std::vector<int> headerIds;
                headerIds.push_back(10 + rowIndex * kColCount);  // Row header
                headerIds.push_back(10 + colIndex);  // Col header.
                cell->fAttributes.appendNodeIdArray(
                    "Table", "Headers", headerIds);
            }

            if (cellIndex == 13) {
                cell->fAttributes.appendInt("Table", "RowSpan", 2);
            } else if (cellIndex == 14 || cellIndex == 18) {
                cell->fAttributes.appendInt("Table", "ColSpan", 2);
            } else if (rowIndex == 0 || colIndex == 0) {
                cell->fAttributes.appendName(
                    "Table", "Scope", rowIndex == 0 ? "Column" : "Row");
            }
            cells.push_back(std::move(cell));
        }
        rows.push_back(std::move(row));
    }
    root->fChildVector.push_back(std::move(table));

    metadata.fStructureElementTreeRoot = root.get();
    sk_sp<SkDocument> document = SkPDF::MakeDocument(
        &outputStream, metadata);

    SkPaint paint;
    paint.setColor(SK_ColorBLACK);

    SkCanvas* canvas =
            document->beginPage(pageSize.width(),
                                pageSize.height());
    SkPDF::SetNodeId(canvas, 2);
    SkFont font(ToolUtils::DefaultTypeface(), 36);
    canvas->drawString("Tagged PDF Table", 72, 72, font, paint);

    font.setSize(14);
    for (int rowIndex = 0; rowIndex < kRowCount; rowIndex++) {
        for (int colIndex = 0; colIndex < kColCount; colIndex++) {
            int cellIndex = rowIndex * kColCount + colIndex;
            const char* str = cellData[cellIndex];
            if (!str)
                continue;

            int x = 72 + colIndex * 108 + (colIndex > 0 ? 72 : 0);
            int y = 144 + rowIndex * 48;

            SkPDF::SetNodeId(canvas, 10 + cellIndex);
            canvas->drawString(str, x, y, font, paint);
        }
    }

    document->endPage();
    document->close();
    outputStream.flush();
}

// The structure tree is written as given, including the elements which no content was drawn into.
// A table cell which draws nothing must stay in its row, otherwise the row ends up with fewer
// cells than the other rows of the table (PDF/UA-1, 7.2: "table rows shall have the same number of
// columns").
DEF_TEST(SkPDF_tagged_keeps_elements_without_content, r) {
    REQUIRE_PDF_DOCUMENT(SkPDF_tagged_keeps_elements_without_content, r);

    SkPDF::Metadata metadata;
    metadata.fTitle = "Tagged Table With Empty Cells";
    metadata.fCreator = "Skia";
    metadata.allowNoJpegs = true;
    metadata.fOutline = SkPDF::Metadata::Outline::StructureElementHeaders;

    int nextNodeId = 1;
    auto makeElement = [&nextNodeId](const char* type) -> std::unique_ptr<PDFTag> {
        auto element = std::make_unique<PDFTag>();
        element->fNodeId = nextNodeId++;
        element->fTypeString = type;
        return element;
    };

    // Builds Table > (THead > TR > TH, TH), (TBody > TR > TD, TD ...) and returns the cells.
    auto makeTable = [&makeElement](PDFTag* parent, int bodyRowCount) -> std::vector<PDFTag*> {
        std::vector<PDFTag*> cells;
        auto table = makeElement("Table");

        auto head = makeElement("THead");
        auto headRow = makeElement("TR");
        for (int column = 0; column < 2; column++) {
            auto cell = makeElement("TH");
            cell->fAttributes.appendName("Table", "Scope", "Column");
            cells.push_back(cell.get());
            headRow->fChildVector.push_back(std::move(cell));
        }
        head->fChildVector.push_back(std::move(headRow));
        table->fChildVector.push_back(std::move(head));

        auto body = makeElement("TBody");
        for (int row = 0; row < bodyRowCount; row++) {
            auto bodyRow = makeElement("TR");
            for (int column = 0; column < 2; column++) {
                // Text is tagged as a paragraph inside of the cell, like QuestPDF does.
                auto cell = makeElement("TD");
                auto paragraph = makeElement("P");
                cells.push_back(paragraph.get());
                cell->fChildVector.push_back(std::move(paragraph));
                bodyRow->fChildVector.push_back(std::move(cell));
            }
            body->fChildVector.push_back(std::move(bodyRow));
        }
        table->fChildVector.push_back(std::move(body));

        parent->fChildVector.push_back(std::move(table));
        return cells;
    };

    auto root = makeElement("Document");

    // The first table has content in some cells only:
    //   header:  "Name" | (blank)
    //   row 1:   "a"    | (blank)
    //   row 2:   (blank)| (blank)
    //   row 3:   "e"    | "f"
    std::vector<PDFTag*> cells = makeTable(root.get(), 3);
    const char* cellText[] = {"Name", nullptr, "a", nullptr, nullptr, nullptr, "e", "f"};

    // The second table draws nothing at all.
    makeTable(root.get(), 1);

    // A heading which draws nothing: it is written, but it is not on any page, so it must not
    // get an outline entry. The heading with text does get one.
    auto hiddenHeading = makeElement("H1");
    hiddenHeading->fAlt = "Hidden heading";
    root->fChildVector.push_back(std::move(hiddenHeading));
    auto visibleHeading = makeElement("H1");
    visibleHeading->fAlt = "Visible heading";
    int visibleHeadingId = visibleHeading->fNodeId;
    root->fChildVector.push_back(std::move(visibleHeading));

    metadata.fStructureElementTreeRoot = root.get();

    SkDynamicMemoryWStream outputStream;
    sk_sp<SkDocument> document = SkPDF::MakeDocument(&outputStream, metadata);

    SkPaint paint;
    paint.setColor(SK_ColorBLACK);
    SkFont font(ToolUtils::DefaultTypeface(), 14);
    SkCanvas* canvas = document->beginPage(612, 792);
    for (size_t i = 0; i < cells.size(); i++) {
        if (!cellText[i]) {
            continue;
        }
        SkPDF::SetNodeId(canvas, cells[i]->fNodeId);
        canvas->drawString(cellText[i], 72 + 144 * (i % 2), 72 + 24 * (i / 2), font, paint);
    }
    SkPDF::SetNodeId(canvas, visibleHeadingId);
    canvas->drawString("Visible heading", 72, 400, font, paint);
    document->endPage();
    document->close();

    sk_sp<SkData> pdfData = outputStream.detachAsData();
    SkSpan data(static_cast<const char*>(pdfData->data()), pdfData->size());

    auto count = [&data](SkSpan<const char> needle) -> int {
        int found = 0;
        auto begin = data.begin();
        while ((begin = std::search(begin, data.end(), needle.begin(), needle.end() - 1))
               != data.end())
        {
            ++begin;
            ++found;
        }
        return found;
    };

    // Both tables are complete: 1 header row and 3 body rows, 1 header row and 1 body row.
    REPORTER_ASSERT(r, count(SkSpan("/S /Table\n")) == 2);
    REPORTER_ASSERT(r, count(SkSpan("/S /THead\n")) == 2);
    REPORTER_ASSERT(r, count(SkSpan("/S /TBody\n")) == 2);
    REPORTER_ASSERT(r, count(SkSpan("/S /TR\n")) == 6);
    REPORTER_ASSERT(r, count(SkSpan("/S /TH\n")) == 4);
    REPORTER_ASSERT(r, count(SkSpan("/S /TD\n")) == 8);
    REPORTER_ASSERT(r, count(SkSpan("/S /P\n")) == 8);
    REPORTER_ASSERT(r, count(SkSpan("/S /H1\n")) == 2);

    // An element without content has no kids. It must not write an empty /K array.
    REPORTER_ASSERT(r, count(SkSpan("/K []")) == 0);

    // Only the heading which was drawn is in the outline.
    REPORTER_ASSERT(r, count(SkSpan("/Title (Visible heading)")) == 1);
    REPORTER_ASSERT(r, count(SkSpan("/Title (Hidden heading)")) == 0);
}

#endif
