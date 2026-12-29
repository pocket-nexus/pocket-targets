/* SPDX-License-Identifier: MIT */
/* pocket_bus/src/wires.c on the computer. Prints the JSON of the ports. */
#include "fake-idf.h"
#include <stdlib.h>

char calls[4096];
esp_err_t i2c_result;
/* glibc before 2.38 has none */
#if defined(__linux__)
static size_t test_strlcpy(char *to, const char *from, size_t size) {
  snprintf(to, size, "%s", from);
  return strlen(from);
}
#define strlcpy test_strlcpy
#endif
#include "wires.c"

static int failed;
/* Runs one transaction; compares its status, what it read (hex) and the calls
 * it made (NULL: any). */
static void expect(int line, int port, uint8_t op, const char *payload,
                   int status, const char *read, const char *made) {
  uint8_t bytes[128], *out;
  size_t length = strlen(payload) / 2, got;
  for (size_t i = 0; i < length; i++)
    sscanf(payload + i * 2, "%2hhx", &bytes[i]);
  /* Its own block, so that the sanitizer sees a read past the end. */
  uint8_t *exact = malloc(length ? length : 1);
  memcpy(exact, bytes, length);
  calls[0] = 0;
  const int is = wires_run(port, op, exact, length, &out, &got);
  char hex[256] = "";
  for (size_t i = 0; i < got && i < 100; i++)
    snprintf(hex + i * 2, 3, "%02x", out[i]);
  if (is != status || strcmp(hex, read) || (made && strcmp(calls, made))) {
    fprintf(stderr, "line %d: status %d, read %s, calls: %s\n", line, is, hex, calls);
    failed = 1;
  }
  free(out);
  free(exact);
}
#define EXPECT(...) expect(__LINE__, __VA_ARGS__)

int main(void) {
  const char *ports = wires_init("A:2,1;B:40,30");
  puts(ports);
  free((void *)ports); /* the firmware keeps it for ever */
  const int a = wires_port("A"), b = wires_port("B");
  if (a != 0 || b != 1 || wires_port("C") != -1)
    return 1;

  /* SHT30: a command, then a read without a register */
  EXPECT(a, 1, "440102640002240100" "00" "03000600", 0, "b0b0b0b0b0b0", "bus(2,1) to(44) W2400 R6 ");
  /* a register read; the bus and the address stay */
  EXPECT(a, 1, "440101640001" "d00200", 0, "d0d0", "Wd0,R2 ");
  /* a write of the register alone */
  EXPECT(a, 1, "620101640002" "210000", 0, "", "to(62) W21 ");
  EXPECT(a, 2, "701400", 0, "", "probe(70,20) ");
  i2c_result = ESP_ERR_NOT_FOUND;
  EXPECT(a, 2, "701400", BUS_NACK, "", NULL);
  i2c_result = ESP_ERR_INVALID_RESPONSE;
  EXPECT(a, 1, "620101640001" "d00200", BUS_NACK, "", NULL);
  i2c_result = ESP_ERR_TIMEOUT;
  EXPECT(a, 1, "620101640001" "d00200", BUS_TIMEOUT, "", NULL);
  i2c_result = 0;

  /* Broken scripts touch nothing. */
  static const char *const broken[] = {
      "", "44", "4401016400", "44010064000124" "0100", "440201640001d00200",
      "440101640001d002", "440101640001d00000", "440101640002240200" "00",
      "440101640002240100" "0000", "440101640004000100", "ff0101640001d00200",
      "440101640001d0ffff"};
  for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++)
    EXPECT(a, 1, broken[i], BUS_INVALID, "", "");
  EXPECT(b, 1, "440101640001d00200", BUS_UNSUPPORTED, "", "");

  /* A wire takes the port from I2C, and I2C takes it back. */
  EXPECT(a, 5, "0001", 0, "", "nobus set(2,1) gpio(3) ");
  EXPECT(a, 4, "00", 0, "01", "");
  EXPECT(a, 5, "0000", 0, "", "set(2,0) ");
  EXPECT(a, 4, "01", 0, "01", "gpio(1) ");
  EXPECT(a, 2, "701400", 0, "", "reset(2) reset(1) bus(2,1) probe(70,20) ");
  EXPECT(a, 3, "0102", 0, "", "nobus gpio(1) ");
  EXPECT(a, 3, "0003", 0, "", "set(2,0) gpio(3) ");
  EXPECT(b, 5, "0001", BUS_UNSUPPORTED, "", "");
  EXPECT(b, 3, "0003", BUS_UNSUPPORTED, "", "");

  /* 50 Hz, 1.5 ms of 20 */
  EXPECT(a, 7, "00320000003313", 0, "", "reset(2) timer1(50,13) pwm4(2,614) ");
  EXPECT(a, 7, "0032000000ffff", 0, "", "timer1(50,13) duty4(8192) ");
  EXPECT(a, 7, "01e8030000ff7f", 0, "", "reset(1) timer2(1000,13) pwm5(1,4096) ");
  EXPECT(b, 7, "01e8030000ff7f", BUS_BUSY, "", NULL);
  EXPECT(a, 7, "0100000000ff7f", 0, "", "stop5 reset(1) set(1,0) gpio(3) ");
  EXPECT(b, 7, "01e8030000ff7f", 0, "", NULL);
  EXPECT(a, 7, "0001000000ff7f", BUS_INVALID, "", "");

  EXPECT(a, 8, "00ff00000000ff", 0, "", "stop4 reset(2) rmt(2) pixels6 ");
  EXPECT(a, 8, "00ff0000", 0, "", "pixels3 ");
  EXPECT(a, 8, "01ff0000", 0, "", "reset(1) normt rmt(1) pixels3 ");
  EXPECT(a, 8, "00", BUS_INVALID, "", "");

  EXPECT(a, 6, "00", 0, "1c0c", NULL);
  EXPECT(b, 6, "01", BUS_UNSUPPORTED, "", "");
  EXPECT(a, 6, "02", BUS_INVALID, "", "");
  EXPECT(a, 9, "b8010000", BUS_UNSUPPORTED, "", "");
  EXPECT(a, 10, "00", BUS_INVALID, "", "");
  return failed;
}
