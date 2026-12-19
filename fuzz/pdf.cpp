// libFuzzer: PDF documents (picture.h's blit_pdf_*: CoreGraphics and PDFKit
// on a Mac, poppler's programs elsewhere, which makes it slow there): opened,
// and its first and last pages measured, drawn small and read for text,
// links and the outline, as the PDF tab does.
#include <cstdint>
#include <initializer_list>

#include "picture.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    char err[256];
    BlitPdf* pdf = blit_pdf_open(data, size, err, sizeof err);
    if (!pdf) return 0;
    if (blit_pdf_locked(pdf)) (void)blit_pdf_unlock(pdf, "");
    const int pages = blit_pdf_pages(pdf);
    for (const int page : {0, pages - 1, pages}) {  // (and one past the last, which is none)
        double w = 0, h = 0;
        blit_pdf_page_size(pdf, page, &w, &h);
        BlitPicture p{};
        if (blit_pdf_render(pdf, page, 0.25, 0, 0, 64, 64, &p)) blit_picture_free(&p);
        BlitPdfText t{};
        if (blit_pdf_text(pdf, page, 1, &t)) blit_pdf_text_free(&t);
        BlitPdfLink* links = nullptr;
        const int n = blit_pdf_links(pdf, page, &links);
        if (n > 0) blit_pdf_links_free(links, n);
        if (pages <= 1) break;
    }
    BlitPdfHeading* heads = nullptr;
    const int n = blit_pdf_outline(pdf, &heads);
    if (n > 0) blit_pdf_outline_free(heads, n);
    blit_pdf_close(pdf);
    return 0;
}
