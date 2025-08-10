/*
 * SPDX-FileCopyrightText: 2022-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <string.h>
#include <stdarg.h>
#include "esp_partition.h"
#include "esp_check.h"
#include "tinyusb.h"
#include "tusb_msc_storage.h"
#include "tusb_cdc_acm.h"
#include "sampler.h"

#include <fcntl.h>
#include "esp_console.h"
#include "linenoise/linenoise.h"
#include "argtable3/argtable3.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "tusb_console.h"

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif





#define BASE_PATH "/usb" // base path to mount the partition

static const char *TAG = "example_main";
static uint8_t rx_buf[CONFIG_TINYUSB_CDC_RX_BUFSIZE + 1];

// Console task handle
static TaskHandle_t console_task_handle = NULL;

// Stream task control
static TaskHandle_t stream_task_handle = NULL;
static volatile bool stream_running = false;

// Forward declarations
static void register_stream_cmd(void);

// Example console commands
static struct {
    struct arg_str *name;
    struct arg_end *end;
} hello_args;

static int hello_cmd(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **) &hello_args);
    if (nerrors != 0) {
        arg_print_errors(stderr, hello_args.end, argv[0]);
        return 1;
    }

    if (hello_args.name->count > 0) {
        printf("Hello %s!\r\n", hello_args.name->sval[0]);
    } else {
        printf("Hello World!\r\n");
    }
    return 0;
}

static void register_hello_cmd(void)
{
    hello_args.name = arg_str0(NULL, NULL, "<name>", "Name to greet");
    hello_args.end = arg_end(2);

    const esp_console_cmd_t hello_cmd_def = {
        .command = "hello",
        .help = "Say hello",
        .hint = NULL,
        .func = &hello_cmd,
        .argtable = &hello_args
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&hello_cmd_def));
}

static struct {
    struct arg_int *pin;
    struct arg_int *level;
    struct arg_end *end;
} gpio_set_args;

static int gpio_set_cmd(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **) &gpio_set_args);
    if (nerrors != 0) {
        arg_print_errors(stderr, gpio_set_args.end, argv[0]);
        return 1;
    }

    int pin = gpio_set_args.pin->ival[0];
    int level = gpio_set_args.level->ival[0];
    
    if (pin < 0 || pin > 48) {
        printf("Error: Invalid pin number (0-48)\r\n");
        return 1;
    }
    
    if (level != 0 && level != 1) {
        printf("Error: Level must be 0 or 1\r\n");
        return 1;
    }

    // Configure GPIO
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, level);
    
    printf("GPIO %d set to %d\r\n", pin, level);
    return 0;
}

static void register_gpio_cmd(void)
{
    gpio_set_args.pin = arg_int1(NULL, NULL, "<pin>", "GPIO pin number");
    gpio_set_args.level = arg_int1(NULL, NULL, "<level>", "Output level (0 or 1)");
    gpio_set_args.end = arg_end(2);

    const esp_console_cmd_t gpio_cmd_def = {
        .command = "gpio",
        .help = "Set GPIO pin level",
        .hint = NULL,
        .func = &gpio_set_cmd,
        .argtable = &gpio_set_args
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&gpio_cmd_def));
}

static int system_info_cmd(int argc, char **argv)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    
    printf("System Information:\r\n");
    printf("  IDF Version: %s\r\n", esp_get_idf_version());
    printf("  Chip: %s\r\n", CONFIG_IDF_TARGET);
    printf("  Cores: %d\r\n", chip_info.cores);
    printf("  Revision: %d\r\n", chip_info.revision);
    printf("  Flash: %d MB %s\r\n", 
           spi_flash_get_chip_size() / (1024 * 1024),
           (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");
    printf("  Free heap: %d bytes\r\n", esp_get_free_heap_size());
    printf("  Minimum free heap: %d bytes\r\n", esp_get_minimum_free_heap_size());
    
    return 0;
}

static void register_system_cmd(void)
{
    const esp_console_cmd_t cmd = {
        .command = "sysinfo",
        .help = "Show system information",
        .hint = NULL,
        .func = &system_info_cmd,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

static void initialize_console(void)
{
    /* Initialize the console */
    esp_console_config_t console_config = {
        .max_cmdline_args = 8,
        .max_cmdline_length = 256,
#if CONFIG_LOG_COLORS
        .hint_color = atoi(LOG_COLOR_CYAN)
#endif
    };
    ESP_ERROR_CHECK(esp_console_init(&console_config));

    /* Configure linenoise line completion library */
    linenoiseSetMultiLine(1);
    linenoiseSetCompletionCallback(&esp_console_get_completion);
    linenoiseSetHintsCallback((linenoiseHintsCallback*) &esp_console_get_hint);
    linenoiseHistorySetMaxLen(100);

    /* Register commands */
    esp_console_register_help_command();
    register_hello_cmd();
    register_gpio_cmd();
    register_system_cmd();
    register_stream_cmd();
}

static void console_task(void *arg)
{
    initialize_console();
    
    char line_buffer[256];
    int line_pos = 0;
    
    // Use official TinyUSB console redirection
    ESP_ERROR_CHECK(esp_tusb_init_console(TINYUSB_CDC_ACM_0));
    
    // Send welcome message
    const char* welcome = "\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    welcome = "==================================================\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    welcome = "  ESP32 USB Composite Device Console\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    welcome = "==================================================\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    welcome = "Type 'help' to see available commands.\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    welcome = "Commands: hello, gpio, sysinfo, stream\r\n\r\n";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)welcome, strlen(welcome));
    
    const char* prompt = "esp32> ";
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)prompt, strlen(prompt));
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);

    uint8_t ch;
    size_t rx_size;
    
    while (true) {
        // Read one character at a time
        esp_err_t ret = tinyusb_cdcacm_read(TINYUSB_CDC_ACM_0, &ch, 1, &rx_size);
        if (ret == ESP_OK && rx_size > 0) {
            if (ch == '\r' || ch == '\n') {
                // End of line - process command
                if (line_pos > 0) {
                    line_buffer[line_pos] = '\0';
                    
                    // Echo newline
                    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)"\r\n", 2);
                    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
                    
                    // Process command using esp_console
                    int command_ret;
                    esp_err_t err = esp_console_run(line_buffer, &command_ret);
                    
                    if (err == ESP_ERR_NOT_FOUND) {
                        const char* msg = "Unrecognized command. Type 'help' for available commands.\r\n";
                        tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)msg, strlen(msg));
                    } else if (err == ESP_ERR_INVALID_ARG) {
                        // Empty command, do nothing
                    } else if (err == ESP_OK && command_ret != ESP_OK) {
                        char error_msg[128];
                        snprintf(error_msg, sizeof(error_msg), "Command returned error: 0x%x (%s)\r\n", 
                                command_ret, esp_err_to_name(command_ret));
                        tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)error_msg, strlen(error_msg));
                    } else if (err != ESP_OK) {
                        char error_msg[128];
                        snprintf(error_msg, sizeof(error_msg), "Internal error: %s\r\n", esp_err_to_name(err));
                        tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)error_msg, strlen(error_msg));
                    }
                    
                    line_pos = 0;
                } else {
                    // Empty line
                    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)"\r\n", 2);
                }
                
                // Send prompt
                tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)prompt, strlen(prompt));
                tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
                
            } else if (ch == '\b' || ch == 127) {
                // Backspace
                if (line_pos > 0) {
                    line_pos--;
                    // Send backspace sequence to terminal
                    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)"\b \b", 3);
                    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
                }
            } else if (ch >= 32 && ch < 127) {
                // Printable character
                if (line_pos < sizeof(line_buffer) - 1) {
                    line_buffer[line_pos++] = ch;
                    // Echo character
                    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, &ch, 1);
                    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
                }
            }
        } else {
            // No data available, yield to other tasks
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

/**
 * @brief CDC device line change callback
 *
 * CDC device signals, that the DTR, RTS states changed
 *
 * @param[in] itf   CDC device index
 * @param[in] event CDC event type
 */
void tinyusb_cdc_line_state_changed_callback(int itf, cdcacm_event_t *event)
{
    int dtr = event->line_state_changed_data.dtr;
    int rts = event->line_state_changed_data.rts;
    ESP_LOGI(TAG, "Line state changed on channel %d: DTR:%d, RTS:%d", itf, dtr, rts);
}

static bool file_exists(const char *file_path)
{
    struct stat buffer;
    return stat(file_path, &buffer) == 0;
}

static void file_operations(void)
{
    const char *directory = "/usb/esp";
    const char *file_path = "/usb/esp/test.txt";

    struct stat s = {0};
    bool directory_exists = stat(directory, &s) == 0;
    if (!directory_exists) {
        if (mkdir(directory, 0775) != 0) {
            ESP_LOGE(TAG, "mkdir failed with errno: %s", strerror(errno));
        }
    }

    if (!file_exists(file_path)) {
        ESP_LOGI(TAG, "Creating file");
        FILE *f = fopen(file_path, "w");
        if (f == NULL) {
            ESP_LOGE(TAG, "Failed to open file for writing");
            return;
        }
        fprintf(f, "Hello World!\n");
        fclose(f);
    }

    FILE *f;
    ESP_LOGI(TAG, "Reading file");
    f = fopen(file_path, "r");
    if (f == NULL) {
        ESP_LOGE(TAG, "Failed to open file for reading");
        return;
    }
    char line[64];
    fgets(line, sizeof(line), f);
    fclose(f);
    // strip newline
    char *pos = strchr(line, '\n');
    if (pos) {
        *pos = '\0';
    }
    ESP_LOGI(TAG, "Read from file: '%s'", line);
}

static esp_err_t storage_init_spiflash(wl_handle_t *wl_handle)
{
    ESP_LOGI(TAG, "Initializing wear levelling");

    const esp_partition_t *data_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, NULL);
    if (data_partition == NULL) {
        ESP_LOGE(TAG, "Failed to find FATFS partition. Check the partition table.");
        return ESP_ERR_NOT_FOUND;
    }

    return wl_mount(data_partition, wl_handle);
}

// Stream control structure
typedef struct {
    uint32_t duration_ms;
    uint32_t rate_kbps;
    bool binary_mode;
} stream_params_t;

static void stream_task(void *arg)
{
    stream_params_t *params = (stream_params_t *)arg;

    ESP_LOGI(TAG, "Stream task started with duration: %d ms, rate: %d kbps, binary mode: %s",
             params->duration_ms, params->rate_kbps, params->binary_mode ? "enabled" : "disabled");

    // Calculate timing parameters
    uint32_t bytes_per_second = params->rate_kbps * 1024;
    uint32_t chunk_size = 1024; // 1KB chunks for good throughput
    uint32_t delay_us = (chunk_size * 1000000) / bytes_per_second;
    
    // Create data buffer
    uint8_t *data_buffer = malloc(chunk_size);
    if (!data_buffer) {
        ESP_LOGE(TAG, "Failed to allocate streaming buffer");
        goto cleanup;
    }
    
    uint32_t start_time = esp_timer_get_time() / 1000;
    uint32_t bytes_sent = 0;
    uint32_t packet_count = 0;
    
    while (stream_running && 
           ((esp_timer_get_time() / 1000) - start_time) < params->duration_ms) {
        
        uint32_t chunk_start = esp_timer_get_time();
        
        if (params->binary_mode) {
            // Binary mode: send [STREAM] prefix + length + binary data
            char prefix[64];
            int prefix_len = snprintf(prefix, sizeof(prefix), "[STREAM:%d] ", chunk_size);
            
            // Send prefix
            tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)prefix, prefix_len);
            
            // Update test pattern
            for (uint32_t i = 0; i < chunk_size; i++) {
                data_buffer[i] = (uint8_t)((packet_count + i) & 0xFF);
            }
            
            // Send binary data
            size_t written = 0;
            while (written < chunk_size && stream_running) {
                size_t to_write = chunk_size - written;
                esp_err_t ret = tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, 
                                                          data_buffer + written, to_write);
                if (ret == ESP_OK) {
                    written += to_write;
                } else {
                    vTaskDelay(pdMS_TO_TICKS(1));
                }
            }
            
            // Add newline for packet separation
            tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)"\r\n", 2);
            
            bytes_sent += prefix_len + chunk_size + 2;
            
        } else {
            // Text mode: send formatted text data
            char text_buffer[256];
            int len = snprintf(text_buffer, sizeof(text_buffer),
                              "[STREAM] Packet %d, Time: %d ms, Rate: %d KB/s\r\n",
                              packet_count, 
                              (uint32_t)((esp_timer_get_time() / 1000) - start_time),
                              params->rate_kbps);
            
            tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)text_buffer, len);
            bytes_sent += len;
        }
        
        packet_count++;
        
        // Flush every 8 packets to maintain throughput
        if (packet_count % 8 == 0) {
            tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
        }
        
        // Precise timing control
        uint32_t elapsed_us = esp_timer_get_time() - chunk_start;
        if (elapsed_us < delay_us) {
            esp_rom_delay_us(delay_us - elapsed_us);
        }
    }
    
    // Final flush
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
    
    uint32_t total_time_ms = (esp_timer_get_time() / 1000) - start_time;
    uint32_t actual_rate = total_time_ms > 0 ? (bytes_sent / total_time_ms) : 0;
    
    char final_msg[128];
    int msg_len = snprintf(final_msg, sizeof(final_msg),
                          "[STREAM] Complete: %d bytes in %d ms (%.1f KB/s)\r\n",
                          bytes_sent, total_time_ms, (float)actual_rate);
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (uint8_t*)final_msg, msg_len);
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
    
cleanup:
    if (data_buffer) {
        free(data_buffer);
    }
    if (params) {
        free(params);
    }
    stream_running = false;
    stream_task_handle = NULL;
    vTaskDelete(NULL);
}

static struct {
    struct arg_int *duration;
    struct arg_int *rate;
    struct arg_lit *binary;
    struct arg_end *end;
} stream_args;

static int stream_cmd(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **) &stream_args);
    if (nerrors != 0) {
        arg_print_errors(stderr, stream_args.end, argv[0]);
        return 1;
    }

    if (stream_running) {
        printf("Error: Stream already running. Please stop the current stream before starting a new one.\r\n");
        return 1;
    }

    // Allocate parameters dynamically so they persist for the task
    stream_params_t *params = malloc(sizeof(stream_params_t));
    if (!params) {
        printf("Error: Failed to allocate memory for stream parameters.\r\n");
        return 1;
    }

    // Set default values and override with user input
    params->duration_ms = (stream_args.duration->count > 0) ? stream_args.duration->ival[0] : 5000;
    params->rate_kbps = (stream_args.rate->count > 0) ? stream_args.rate->ival[0] : 100;
    params->binary_mode = stream_args.binary->count > 0;

    // Validate parameters
    if (params->duration_ms <= 0 || params->duration_ms > 60000) {
        printf("Error: Duration must be between 1-60000 ms.\r\n");
        free(params);
        return 1;
    }
    
    if (params->rate_kbps <= 0 || params->rate_kbps > 1000) {
        printf("Error: Rate must be between 1-1000 KB/s.\r\n");
        free(params);
        return 1;
    }

    stream_running = true;

    // Create stream task
    BaseType_t ret = xTaskCreate(&stream_task, "stream_task", 4096, params, 10, &stream_task_handle);
    if (ret != pdPASS) {
        printf("Error: Failed to create stream task.\r\n");
        free(params);
        stream_running = false;
        return 1;
    }

    printf("Starting stream: duration = %d ms, rate = %d kbps, binary mode = %s\r\n",
           params->duration_ms, params->rate_kbps, params->binary_mode ? "enabled" : "disabled");

    return 0;
}

static void register_stream_cmd(void)
{
    stream_args.duration = arg_int0("d", "duration", "<ms>", "Stream duration in milliseconds (default: 5000)");
    stream_args.rate = arg_int0("r", "rate", "<kbps>", "Stream rate in KB/s (default: 100)");
    stream_args.binary = arg_lit0("b", "binary", "Use binary mode instead of text mode");
    stream_args.end = arg_end(2);

    const esp_console_cmd_t cmd = {
        .command = "stream",
        .help = "Start high-speed data streaming over CDC",
        .hint = NULL,
        .func = &stream_cmd,
        .argtable = &stream_args
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

void app_main(void)
{
    ESP_LOGI(TAG, "Initializing storage...");

    static wl_handle_t wl_handle = WL_INVALID_HANDLE;
    ESP_ERROR_CHECK(storage_init_spiflash(&wl_handle));

    const tinyusb_msc_spiflash_config_t config_spi = {
        .wl_handle = wl_handle
    };
    ESP_ERROR_CHECK(tinyusb_msc_storage_init_spiflash(&config_spi));
    ESP_ERROR_CHECK(tinyusb_msc_storage_mount(BASE_PATH));
    file_operations();

    ESP_LOGI(TAG, "USB Composite initialization");
    const tinyusb_config_t tusb_cfg = {
        .device_descriptor = NULL,
        .string_descriptor = NULL,
        .string_descriptor_count = 0,
        .external_phy = false,
#if (TUD_OPT_HIGH_SPEED)
        .fs_configuration_descriptor = NULL,
        .hs_configuration_descriptor = NULL,
        .qualifier_descriptor = NULL,
#else
        .configuration_descriptor = NULL,
#endif // TUD_OPT_HIGH_SPEED
    };
    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

    tinyusb_config_cdcacm_t acm_cfg = {
        .usb_dev = TINYUSB_USBDEV_0,
        .cdc_port = TINYUSB_CDC_ACM_0,
        .rx_unread_buf_sz = 64,
        .callback_rx = NULL, // No callback - console task will read directly
        .callback_rx_wanted_char = NULL,
        .callback_line_state_changed = NULL,
        .callback_line_coding_changed = NULL
    };

    ESP_ERROR_CHECK(tusb_cdc_acm_init(&acm_cfg));
    ESP_ERROR_CHECK(tinyusb_cdcacm_register_callback(
                        TINYUSB_CDC_ACM_0,
                        CDC_EVENT_LINE_STATE_CHANGED,
                        &tinyusb_cdc_line_state_changed_callback));

    ESP_LOGI(TAG, "USB Composite initialization DONE");

    // Wait a bit for USB to be ready
    vTaskDelay(pdMS_TO_TICKS(1000));

    // Create console task
    xTaskCreate(&console_task, "console_task", 4096, NULL, 10, &console_task_handle);

    // Main application loop - just keep the task alive
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        // Add any other non-console application logic here
    }
}