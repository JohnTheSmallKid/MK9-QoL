// Patches a ui_s_options movie pulled out of the game files and writes it out,
// so the result can be checked without starting the game.
#include "../src/swf_patch.h"
#include <stdio.h>
#include <vector>

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: swf_layout_check ui_s_options.swf out.swf\n");
        return 2;
    }
    FILE *f = nullptr;
    if (fopen_s(&f, argv[1], "rb") || !f)
        return 1;
    std::vector<uint8_t> in;
    int c;
    while ((c = fgetc(f)) != EOF)
        in.push_back(static_cast<uint8_t>(c));
    fclose(f);

    std::vector<uint8_t> out;
    if (!swf_patch::PatchOptionsMovie(in.data(), in.size(), out)) {
        printf("not patched\n");
        return 1;
    }
    if (fopen_s(&f, argv[2], "wb") || !f)
        return 1;
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    printf("patched: %zu -> %zu bytes, six row panel %s\n", in.size(), out.size(),
           swf_patch::six_row_panel_added ? "added" : "not added");
    return 0;
}
