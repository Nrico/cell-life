// Runs the real src/main.cpp on a computer and saves screens as PPM pictures.
//   host/host SEED FRAMES EVERY FOLDER [key@frame ...]
// Keys are the ones the board takes over USB: v f n s t a p
#include "../src/main.cpp"

uint32_t hostMillis = 0, hostSeed = 1;
std::string hostKeys;
HostSerial Serial;
HostEsp ESP;
HostWiFi WiFi;
uint16_t hostScreen[128 * 128];
uint32_t HostEsp::getChipId() { return hostSeed * 2654435761u; }

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: host SEED FRAMES EVERY FOLDER [key@frame ...]\n"); return 1; }
  hostSeed = atoi(argv[1]);
  int frames = atoi(argv[2]), every = atoi(argv[3]);
  setup();
  for (int i = 0; i < frames; i++) {
    for (int a = 5; a < argc; a++) if (argv[a][1] == '@' && atoi(argv[a] + 2) == i) hostKeys += argv[a][0];
    loop();
    if (every <= 0 || i % every) continue;
    char p[512];
    snprintf(p, sizeof p, "%s/f%06d.ppm", argv[4], i);
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); return 1; }
    fprintf(f, "P6 128 128 255\n");
    for (uint16_t c : hostScreen) { fputc((c >> 11) * 255 / 31, f); fputc(((c >> 5) & 63) * 255 / 63, f); fputc((c & 31) * 255 / 31, f); }
    fclose(f);
  }
}
