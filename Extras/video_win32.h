#ifndef ICMC_VIDEO_WIN32_H
#define ICMC_VIDEO_WIN32_H

#include <stdbool.h>
#include <stdint.h>

void video_open(const char *path);
bool video_poll(void);
unsigned video_steps(void);
unsigned video_read_key(void);
void video_write_cell(uint16_t position, uint16_t value);
void video_present(void);

#endif
