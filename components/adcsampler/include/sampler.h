#pragma once


#ifdef __cplusplus
extern "C" {
#endif

#define BUFFERMAXLEN           5000 // memory is # * 2 * 2


typedef void (*callback_t)();
struct Buffer {
    uint16_t data[BUFFERMAXLEN];
    uint8_t sweep[BUFFERMAXLEN/8+1];
    uint16_t length;
    uint32_t cpu_ticks;
};

//struct Buffer SwapBuffers();
void register_buffer_full_callback(callback_t cb);

void swap_buffers();
struct Buffer* get_active_buffer();
struct Buffer* get_inactive_buffer();

void start_sampling();
void testsampler();


void pause_sampler();
void restart_sampler();

#ifdef __cplusplus
}
#endif
