// Checks what the mod expects from graphics cards by their names.
#include "../src/graphics_card.h"
#include <cstdio>
void log_line(const char*, ...) {}
int main()
{
    const struct { UINT vendor; const char* name; int most; } CARDS[] = {
        { 0x10de, "NVIDIA GeForce RTX 5070 Ti", 5 }, { 0x10de, "NVIDIA GeForce RTX 5050 Laptop GPU", 5 }, { 0x10de, "NVIDIA GeForce RTX 5090 D", 5 },
        { 0x10de, "NVIDIA GeForce RTX 4060", 1 }, { 0x10de, "NVIDIA GeForce RTX 4080 SUPER", 1 }, { 0x10de, "NVIDIA GeForce RTX 4050 Laptop GPU", 1 },
        { 0x10de, "NVIDIA GeForce RTX 3060 Ti", 0 }, { 0x10de, "NVIDIA GeForce RTX 2080 with Max-Q Design", 0 }, { 0x10de, "NVIDIA GeForce GTX 1660", 0 }, { 0x10de, "NVIDIA GeForce MX450", 0 },
        { 0x10de, "NVIDIA RTX 4000 Ada Generation", -1 }, { 0x10de, "NVIDIA RTX PRO 6000 Blackwell", -1 }, { 0x10de, "NVIDIA GeForce RTX 6090", -1 },
        { 0x1002, "AMD Radeon RX 7900 XTX", 0 }, { 0x8086, "Intel(R) Arc(TM) A770 Graphics", 0 } };
    int wrong = 0;
    for (const auto& c : CARDS) if (const int most = graphics_card_most_generated(c.vendor, c.name); most != c.most) { printf("WRONG %s: %d\n", c.name, most); ++wrong; }
    printf("%d cards, %d wrong\n", (int)ARRAYSIZE(CARDS), wrong);
    return wrong;
}
