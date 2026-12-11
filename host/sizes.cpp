// Prints the memory each lamp_core object needs. None of them allocate on the heap.
#include <stdio.h>

#include "gh_runs.h"
#include "http_request.h"
#include "lamp_state.h"
#include "led_frame.h"
#include "router.h"

int main() {
  printf("LampState      %zu bytes\n", sizeof(lamp::LampState));
  printf("HttpRequest    %zu bytes\n", sizeof(lamp::HttpRequest));
  printf("Response       %zu bytes\n", sizeof(lamp::Response));
  printf("GhRunsScanner  %zu bytes\n", sizeof(lamp::GhRunsScanner));
  printf("Rgb[16] frame  %zu bytes\n", sizeof(lamp::Rgb) * 16);
  return 0;
}
