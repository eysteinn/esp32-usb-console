

#include "esp_check.h"
#include "esp_err.h"
#include "driver/spi_master.h"
#include "driver/gptimer.h"
#include "string.h"
#include "sampler.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"



#define TIMER_INTERVAL_US   50  // 10 microseconds = 100 kHz
#define SAMPLERTAG          "SAMPLER"
#define SPI_HOST            SPI2_HOST  // Use SPI2 or SPI3 on ESP32-S3
#define ADC_SPI_SPEED       20000000 // 20 MHz SPI clock for ADS8866


spi_device_handle_t spi_device = NULL;
static uint32_t counter;
uint8_t sweep_state = 0;
SemaphoreHandle_t xSemaphore = NULL;

callback_t bufferFullCB = NULL;

bool run_sampler = false;

double sampling_rate = 0.0;
/*struct Buffer {
    uint16_t data[BUFFERMAXLEN];
    uint16_t length;
};*/

DRAM_ATTR struct Buffer bufferA;
DRAM_ATTR struct Buffer bufferB;
DRAM_ATTR bool selectA = true;

void setup_spi_sampler(spi_host_device_t host_id) {
    ESP_LOGI(SAMPLERTAG, "Setting up spi");
    esp_err_t ret;

    /*spi_bus_config_t buscfg = {
        .miso_io_num = 19,
        .mosi_io_num = 23,
        .sclk_io_num = 18,
        .max_transfer_sz = 4096,
    };*/
    /*spi_bus_config_t buscfg = {
        .miso_io_num = 10,
        .mosi_io_num = -1,       // Not used (read-only)
        .sclk_io_num = 11,
        .max_transfer_sz = 4096,*/
        /*.quadwp_io_num = -1,
        .quadhd_io_num = -1,*/
    /*};
    
    ESP_ERROR_CHECK(spi_bus_initialize(SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));*/

    // ADC (ADS8866) SPI Config
    spi_device_interface_config_t adc_devcfg = {
        .clock_speed_hz = ADC_SPI_SPEED,
        .mode = 0,
        //.spics_io_num = ADC_CS_PIN,
        .spics_io_num = 14,
        .queue_size = 3,
        //.flags = SPI_DEVICE_HALFDUPLEX,
    };
    ret = spi_bus_add_device(host_id, &adc_devcfg, &spi_device);
    ESP_ERROR_CHECK(ret);

	/*ret = spi_device_select(spi, 1);
    assert(ret==ESP_OK);*/


    /*gpio_reset_pin(adc_select_testtimer);
    gpio_set_direction(adc_select_testtimer, GPIO_MODE_OUTPUT);
    gpio_set_level(adc_select_testtimer, 1);*/

    ESP_LOGI(SAMPLERTAG, "Finished setting up spi");
}

inline struct Buffer* get_active_buffer() {
    return selectA ? &bufferA : &bufferB;
}

inline struct Buffer* get_inactive_buffer() {
    return selectA ? &bufferB : &bufferA;
}


void set_bit(int8_t *buffer, size_t bit_index, uint8_t value) {
    size_t byte_index = bit_index / 8;
    uint8_t bit_offset = bit_index % 8;

    if (value) {
        buffer[byte_index] |= (1 << bit_offset);   // Set bit
    } else {
        buffer[byte_index] &= ~(1 << bit_offset);  // Clear bit
    }
}

void add_to_buffer(uint16_t value) {
    struct Buffer *buffer = get_active_buffer();
    assert(buffer != NULL);
    if (buffer->length < BUFFERMAXLEN) {
        buffer->data[buffer->length] = value;
        set_bit(&buffer->sweep, buffer->length, sweep_state);        
        buffer->length++;
    }
    if (buffer->length >= BUFFERMAXLEN) {
        swap_buffers();
        if (bufferFullCB != NULL)
            bufferFullCB();
        //buffer->length = 0;
        //vTaskDelay(1); // Prevent CPU starvation
    }
}

// Returns a copy of the active buffer and switches the active buffer
/*struct Buffer SwapBuffers() {
    selectA = !selectA;
    
    struct Buffer *buffer = get_active_buffer();
    buffer->length = 0;
    
    return selectA ? bufferB : bufferA;
}*/

void swap_buffers() {
    struct Buffer *buffer = get_inactive_buffer();
    //memset(buffer->data, 0, BUFFERMAXLEN * sizeof(uint16_t));
    buffer->length = 0;
    uint32_t ticks = xthal_get_ccount();
    buffer->cpu_ticks = ticks;

    buffer = get_active_buffer();
    buffer->cpu_ticks = ticks - buffer->cpu_ticks;
    selectA = !selectA;
}

void register_buffer_full_callback(callback_t cb) {
    bufferFullCB = cb;
}


/*void stop_sampling() {
    ESP_ERROR_CHECK(gptimer_stop(gptimer));
    spi_device_release_bus(spi_device);
}*/



void polling_read(void *args) {
    uint16_t raw_adc;

    //esp_task_wdt_add(NULL); // Register this task with the watchdog
    spi_transaction_t t;
    while (true) {
        if (!run_sampler) {
            vTaskDelay(pdMS_TO_TICKS(10)); // Delay 10 ms
            continue;
        }
        memset(&t, 0, sizeof(&t));                         // Zero out the transaction
        t.length = 16;
        t.flags = SPI_TRANS_USE_RXDATA | SPI_DEVICE_HALFDUPLEX;

        assert(spi_device != NULL);
        //esp_err_t ret =  spi_device_transmit(spi_device, t); //slower
        esp_err_t ret = spi_device_polling_transmit(spi_device, &t);
        if (ret != ESP_OK) {
            ESP_LOGE(SAMPLERTAG, "SPI Transfer failed!");
        }
        uint8_t *rx_data = t.rx_data;
        raw_adc = (rx_data[0] << 8) | rx_data[1];
        add_to_buffer(raw_adc);
        counter++;
        //esp_task_wdt_reset(); // Reset watchdog to prevent timeout
        //taskYIELD(); // Allow other tasks (including IDLE1) to run
    }
}


void pause_sampler() {
    run_sampler = false;
}

void continue_sampler() {
    run_sampler = true;
}

void restart_sampler() {
    run_sampler = false;
    vTaskDelay(pdMS_TO_TICKS(10));
    struct Buffer *buffer = get_active_buffer();
    buffer->length = 0;
    vTaskDelay(pdMS_TO_TICKS(10));
    run_sampler = true;
}

void get_sampler_rate() {

}

void track_sampling_rate(void*) {
    int64_t start_time = esp_timer_get_time();
    while (true) {
        int64_t end_time = esp_timer_get_time();
        int64_t time_diff = end_time - start_time; // Time difference in microseconds
        start_time = esp_timer_get_time();
        counter = 0;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void testsampler() {
    bufferA.length = 0;
    bufferB.length = 0;

    esp_task_wdt_deinit();

    spi_bus_config_t buscfg = {
        .miso_io_num = 10,
        .mosi_io_num = -1,       // Not used (read-only)
        .sclk_io_num = 11,
        .max_transfer_sz = 4096,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t adc_devcfg = {
        .clock_speed_hz = ADC_SPI_SPEED,
        .mode = 0,
        .spics_io_num = 14,
        .queue_size = 3,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI_HOST, &adc_devcfg, &spi_device));
    ESP_ERROR_CHECK(spi_device_acquire_bus(spi_device, portMAX_DELAY));



    if (xTaskCreatePinnedToCore(polling_read, "PollingReadTask", 2048, NULL, 5, NULL, 1) != pdPASS) {
        ESP_LOGE(SAMPLERTAG, "Unable to start PollingReadTask");
    }
    int64_t start_time = esp_timer_get_time();
    restart_sampler();
    while (true) {
        
        if (counter > 10000) {
            int64_t end_time = esp_timer_get_time();
            int64_t time_diff = end_time - start_time; // Time difference in microseconds

            ESP_LOGI(SAMPLERTAG, "Counter: %lu in %lld millisec   %.2f sps", counter, time_diff/1000, (float)counter/time_diff*1000000.0f);
            start_time = esp_timer_get_time();

            counter = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/*
void deinit_sampler() {
    ESP_ERROR_CHECK(spi_device_release_bus(spi_device));
    ESP_ERROR_CHECK(spi_bus_remove_device(spi_device));
    ESP_ERROR_CHECK(spi_bus_free(SPI_HOST));
    ESP_ERROR_CHECK(gptimer_delete_timer(gptimer));
}*/