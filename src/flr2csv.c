#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#else
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flr2csv_version.h"

#if defined(__TINYC__)
#define FLR2CSV_ACTIVE_COMPILER "TCC"
#elif defined(__clang__)
#define FLR2CSV_ACTIVE_COMPILER "clang"
#elif defined(__GNUC__)
#define FLR2CSV_ACTIVE_COMPILER "GCC"
#else
#define FLR2CSV_ACTIVE_COMPILER "unknown compiler"
#endif
#define FLR2CSV_ACTIVE_BUILD FLR2CSV_BUILD_STRING

#if defined(FLR2CSV_BUILD_ARCH_X64) || defined(__x86_64__)
#define FLR2CSV_ACTIVE_ARCH "x64"
#elif defined(FLR2CSV_BUILD_ARCH_X86) || defined(__i386__)
#define FLR2CSV_ACTIVE_ARCH "x86"
#elif defined(__aarch64__)
#define FLR2CSV_ACTIVE_ARCH "arm64"
#elif defined(__arm__)
#define FLR2CSV_ACTIVE_ARCH "arm"
#else
#define FLR2CSV_ACTIVE_ARCH "unknown architecture"
#endif

#if defined(FLR2CSV_BUILD_OPT_NATIVE)
#define FLR2CSV_ACTIVE_OPTIMIZATION "native"
#elif defined(FLR2CSV_BUILD_OPT_SSE2)
#define FLR2CSV_ACTIVE_OPTIMIZATION "sse2"
#elif defined(FLR2CSV_BUILD_OPT_SSE42)
#define FLR2CSV_ACTIVE_OPTIMIZATION "sse42"
#elif defined(FLR2CSV_BUILD_OPT_AVX2)
#define FLR2CSV_ACTIVE_OPTIMIZATION "avx2"
#else
#define FLR2CSV_ACTIVE_OPTIMIZATION "default"
#endif

#if defined(FLR2CSV_BUILD_FLAVOR_RELEASE)
#define FLR2CSV_ACTIVE_FLAVOR "release"
#else
#define FLR2CSV_ACTIVE_FLAVOR "debug"
#endif

#define FLR2CSV_VERSION_LINE                                          \
    "flr2csv v" FLR2CSV_VERSION_STRING " build " FLR2CSV_ACTIVE_BUILD \
    " (" FLR2CSV_RELEASE_DATE_STRING "), " FLR2CSV_ACTIVE_FLAVOR      \
    " compilation [" FLR2CSV_ACTIVE_COMPILER "; " FLR2CSV_ACTIVE_ARCH "; " FLR2CSV_ACTIVE_OPTIMIZATION "]"

#define CLR_RESET "\x1b[0m"
#define CLR_BRIGHT_BLUE "\x1b[94m"
#define CLR_BRIGHT_WHITE "\x1b[97m"
#define CLR_GREEN "\x1b[32m"
#define CLR_YELLOW "\x1b[33m"
#define CLR_RED "\x1b[31m"

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

#define FLR_HEADER_SIZE 0x5C
#define FLR_FIELD_DESC_SIZE 32
#define FLR_FIELD_NAME_SIZE 16
#define FLR_DB_NAME_OFFSET 0x1C
#define FLR_DB_NAME_SIZE 0x38
#define FLR_RECORD_RUN_CAPACITY 8
#define APP_ARG_CAPACITY 4096
#define APP_MAX_ARGS 8

#ifdef _WIN32
typedef HANDLE app_output;
#define APP_STDOUT GetStdHandle(STD_OUTPUT_HANDLE)
#define APP_STDERR GetStdHandle(STD_ERROR_HANDLE)
#define APP_INVALID_OUTPUT INVALID_HANDLE_VALUE
#else
typedef FILE* app_output;
#define APP_STDOUT stdout
#define APP_STDERR stderr
#define APP_INVALID_OUTPUT NULL
#endif

static bool app_output_valid(app_output out) {
#ifdef _WIN32
    return out && out != INVALID_HANDLE_VALUE;
#else
    return out != NULL;
#endif
}

static bool g_color_enabled = false;

struct flr_header
{
    uint16_t version;
    uint32_t used_size;
    uint32_t record_count;
    uint16_t field_count;
    uint32_t data_offset;
};

struct flr_field
{
    char     name[FLR_FIELD_NAME_SIZE + 1];
    uint16_t display_order;
    bool     uses_leading_zero_padding;
};

struct flr_db_name_info
{
    uint8_t current[FLR_DB_NAME_SIZE];
    size_t  current_length;
    uint8_t previous_tail[FLR_DB_NAME_SIZE];
    size_t  previous_tail_length;
    bool    has_previous;
};

struct flr_record_run
{
    size_t   start;
    uint32_t count;
};

struct flr_record_ref
{
    size_t   start;
    uint16_t length;
};

static bool is_valid_record(const uint8_t* data,
                            size_t         used_size,
                            size_t         start,
                            uint16_t       field_count,
                            uint16_t*      length_out);
static bool write_utf8_codepoint(app_output out, uint32_t codepoint);
static bool get_field_value_bounds(const uint8_t* data,
                                   size_t         field_start,
                                   size_t         field_end,
                                   bool           uses_leading_zero_padding,
                                   size_t*        value_start_out,
                                   size_t*        value_end_out);

static bool app_streq(const char* lhs, const char* rhs) {
    while (*lhs != '\0' && *rhs != '\0') {
        if (*lhs != *rhs)
            return false;

        lhs++;
        rhs++;
    }

    return *lhs == '\0' && *rhs == '\0';
}

static bool app_parse_uint16(const char* text, uint16_t* value_out) {
    uint32_t value = 0;

    if (*text == '\0')
        return false;

    while (*text != '\0') {
        if (*text < '0' || *text > '9')
            return false;

        value = (value * 10u) + (uint32_t)(*text - '0');
        if (value > 0xFFFFu)
            return false;

        text++;
    }

    *value_out = (uint16_t)value;
    return true;
}

static uint8_t app_ascii_lower(uint8_t value) {
    if (value >= 'A' && value <= 'Z')
        return (uint8_t)(value + ('a' - 'A'));

    return value;
}

static bool app_is_ascii_digit(uint8_t value) {
    return value >= '0' && value <= '9';
}

static size_t app_strlen(const char* text) {
    size_t length = 0;

    while (text[length] != '\0')
        length++;

    return length;
}

static void* app_memcpy(void* dst, const void* src, size_t length) {
    uint8_t*       dst_bytes = (uint8_t*)dst;
    const uint8_t* src_bytes = (const uint8_t*)src;

    for (size_t index = 0; index < length; index++)
        dst_bytes[index] = src_bytes[index];

    return dst;
}

static int app_memcmp(const void* lhs, const void* rhs, size_t length) {
    const uint8_t* lhs_bytes = (const uint8_t*)lhs;
    const uint8_t* rhs_bytes = (const uint8_t*)rhs;

    for (size_t index = 0; index < length; index++) {
        if (lhs_bytes[index] != rhs_bytes[index])
            return (int)lhs_bytes[index] - (int)rhs_bytes[index];
    }

    return 0;
}

static void* app_alloc(size_t size, bool zero_memory) {
#ifdef _WIN32
    HANDLE heap = GetProcessHeap();
    DWORD  flags = zero_memory ? HEAP_ZERO_MEMORY : 0;

    if (size == 0)
        size = 1;

    return HeapAlloc(heap, flags, size);
#else
    if (size == 0)
        size = 1;
    return zero_memory ? calloc(1, size) : malloc(size);
#endif
}

static void* app_calloc(size_t count, size_t size) {
    if (count != 0 && size > ((size_t)-1) / count)
        return NULL;

    return app_alloc(count * size, true);
}

static void app_free(void* ptr) {
#ifdef _WIN32
    if (ptr)
        HeapFree(GetProcessHeap(), 0, ptr);
#else
    free(ptr);
#endif
}

static bool app_write_all(app_output handle, const void* data, size_t size) {
#ifdef _WIN32
    const uint8_t* cursor = (const uint8_t*)data;

    while (size > 0) {
        DWORD chunk = size > 0x7fffffffu ? 0x7fffffffu : (DWORD)size;
        DWORD written = 0;

        if (!WriteFile(handle, cursor, chunk, &written, NULL) || written != chunk)
            return false;

        cursor += written;
        size -= written;
    }

    return true;
#else
    return fwrite(data, 1, size, handle) == size;
#endif
}

static bool app_write_char(app_output handle, char value) {
    return app_write_all(handle, &value, 1);
}

static bool app_write_cstring(app_output handle, const char* text) {
    return app_write_all(handle, text, app_strlen(text));
}

static void app_print_stderr(const char* text) {
    app_output stderr_handle = APP_STDERR;

    if (app_output_valid(stderr_handle))
        app_write_cstring(stderr_handle, text);
}

static const char* app_color(const char* code) {
    return g_color_enabled ? code : "";
}

#ifdef _WIN32
static bool app_is_console(app_output handle) {
    DWORD mode;
    return handle != INVALID_HANDLE_VALUE && handle != NULL && GetConsoleMode(handle, &mode);
}

static bool app_auto_detect_color(void) {
    char no_color[2];

    if (GetEnvironmentVariableA("NO_COLOR", no_color, sizeof(no_color)) > 0)
        return false;

    return app_is_console(APP_STDOUT) && app_is_console(APP_STDERR);
}

static void app_enable_ansi_colors(void) {
    app_output handles[2] = {APP_STDOUT, APP_STDERR};

    if (!g_color_enabled)
        return;

    for (size_t index = 0; index < 2; index++) {
        DWORD mode;
        if (app_is_console(handles[index]) && GetConsoleMode(handles[index], &mode))
            SetConsoleMode(handles[index], mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
}

#else
static bool app_auto_detect_color(void) {
    const char* no_color = getenv("NO_COLOR");
    return (!no_color || !*no_color) && isatty(STDOUT_FILENO) && isatty(STDERR_FILENO);
}

static void app_enable_ansi_colors(void) {}
#endif

static void app_write_colored(app_output handle, const char* color, const char* text) {
    app_write_cstring(handle, app_color(color));
    app_write_cstring(handle, text);
    app_write_cstring(handle, app_color(CLR_RESET));
}

static bool app_write_uint32(app_output handle, uint32_t value) {
    char   digits[10];
    size_t length = 0;

    if (value == 0)
        return app_write_char(handle, '0');

    while (value > 0) {
        digits[length++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    while (length > 0) {
        length--;
        if (!app_write_char(handle, digits[length]))
            return false;
    }

    return true;
}

static bool app_write_repeated_char(app_output handle, char value, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (!app_write_char(handle, value))
            return false;
    }

    return true;
}

static uint16_t be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void copy_field_name(char* dst, size_t dst_size, const uint8_t* src) {
    size_t len = 0;

    while (len < FLR_FIELD_NAME_SIZE && src[len] != 0x00)
        len++;

    while (len > 0 && src[len - 1] == 0x20)
        len--;

    if (len >= dst_size)
        len = dst_size - 1;

    app_memcpy(dst, src, len);
    dst[len] = '\0';
}

static void trim_space_bounds(const uint8_t* data, size_t* start, size_t* end) {
    while (*start < *end && data[*start] == 0x20)
        (*start)++;

    while (*end > *start && data[*end - 1] == 0x20)
        (*end)--;
}

static bool has_printable_or_extended_bytes(const uint8_t* data, size_t start, size_t end) {
    for (size_t pos = start; pos < end; pos++) {
        if (data[pos] > 0x20)
            return true;
    }

    return false;
}

static void extract_db_name_info(const uint8_t*           data,
                                 size_t                   used_size,
                                 struct flr_db_name_info* info) {
    const uint8_t* name_data;
    size_t         name_size;
    size_t         terminator_pos;
    size_t         current_end = 0;
    size_t         current_start = 0;
    size_t         previous_start;
    size_t         previous_end;

    if (used_size <= FLR_DB_NAME_OFFSET)
        return;

    name_data = data + FLR_DB_NAME_OFFSET;
    name_size = used_size - FLR_DB_NAME_OFFSET;
    if (name_size > FLR_DB_NAME_SIZE)
        name_size = FLR_DB_NAME_SIZE;

    while (current_end < name_size && name_data[current_end] != 0x00)
        current_end++;

    terminator_pos = current_end;

    trim_space_bounds(name_data, &current_start, &current_end);
    if (current_start < current_end) {
        info->current_length = current_end - current_start;
        app_memcpy(info->current,
                   name_data + current_start,
                   info->current_length);
    }

    if (terminator_pos >= name_size)
        return;

    previous_start = terminator_pos + 1;
    previous_end = previous_start;

    while (previous_end < name_size &&
           name_data[previous_end] != 0x00 &&
           name_data[previous_end] != 0xFF)
        previous_end++;

    trim_space_bounds(name_data, &previous_start, &previous_end);
    if (previous_start < previous_end) {
        info->previous_tail_length = previous_end - previous_start;
        app_memcpy(info->previous_tail,
                   name_data + previous_start,
                   info->previous_tail_length);
        info->has_previous = true;
    }
}

static bool read_entire_file(const char* path, uint8_t** data_out, size_t* size_out) {
#ifdef _WIN32
    HANDLE   file = CreateFileA(path,
                                GENERIC_READ,
                                FILE_SHARE_READ,
                                NULL,
                                OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL,
                                NULL);
    DWORD    file_size_low;
    DWORD    file_size_high = 0;
    uint64_t file_size;
    uint8_t* data;
    size_t   total_read = 0;

    if (file == INVALID_HANDLE_VALUE)
        return false;

    file_size_low = GetFileSize(file, &file_size_high);
    if (file_size_low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR) {
        CloseHandle(file);
        return false;
    }

    file_size = ((uint64_t)file_size_high << 32) | (uint64_t)file_size_low;

    if (file_size > (uint64_t)(size_t)-1) {
        CloseHandle(file);
        return false;
    }

    *size_out = (size_t)file_size;
    data = app_alloc(*size_out, false);
    if (!data) {
        CloseHandle(file);
        return false;
    }

    while (total_read < *size_out) {
        DWORD chunk = (*size_out - total_read) > 0x7fffffffu
                          ? 0x7fffffffu
                          : (DWORD)(*size_out - total_read);
        DWORD read_now = 0;

        if (!ReadFile(file, data + total_read, chunk, &read_now, NULL)) {
            app_free(data);
            CloseHandle(file);
            return false;
        }

        if (read_now == 0)
            break;

        total_read += read_now;
    }

    CloseHandle(file);

    if (total_read != *size_out) {
        app_free(data);
        return false;
    }

#else
    FILE* file = fopen(path, "rb");
    if (!file)
        return false;

    long length = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }

    size_t size = (size_t)length;
    uint8_t* data = app_alloc(size, false);
    bool ok = data && fread(data, 1, size, file) == size;
    fclose(file);
    if (!ok) {
        app_free(data);
        return false;
    }
    *size_out = size;
#endif
    *data_out = data;
    return true;
}

static app_output open_output_file(const char* path) {
#ifdef _WIN32
    return CreateFileA(path,
                       GENERIC_WRITE,
                       0,
                       NULL,
                       CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
#else
    return fopen(path, "wb");
#endif
}

static bool close_output_file(app_output out) {
#ifdef _WIN32
    return CloseHandle(out) != 0;
#else
    return fclose(out) == 0;
#endif
}

static char* build_default_output_path(const char* input_path) {
    size_t input_length = app_strlen(input_path);
    size_t last_separator = (size_t)-1;
    size_t extension_pos = input_length;
    char*  output_path;

    for (size_t index = 0; index < input_length; index++) {
        bool separator = input_path[index] == '/';
#ifdef _WIN32
        separator = separator || input_path[index] == '\\';
#endif
        if (separator) {
            last_separator = index;
            extension_pos = input_length;
            continue;
        }

        if (input_path[index] == '.')
            extension_pos = index;
    }

    if (extension_pos == input_length ||
        (last_separator != (size_t)-1 && extension_pos <= last_separator)) {
        extension_pos = input_length;
    }

    output_path = app_alloc(extension_pos + 5u, false);
    if (!output_path)
        return NULL;

    app_memcpy(output_path, input_path, extension_pos);
    output_path[extension_pos + 0] = '.';
    output_path[extension_pos + 1] = 'c';
    output_path[extension_pos + 2] = 's';
    output_path[extension_pos + 3] = 'v';
    output_path[extension_pos + 4] = '\0';
    return output_path;
}

static bool parse_header(const uint8_t* data, size_t size, struct flr_header* header) {
    uint32_t data_offset_dup;
    uint16_t record_count_dup;

    if (size < FLR_HEADER_SIZE)
        return false;

    if (app_memcmp(data, "72249\0", 6) != 0)
        return false;

    header->version = be16(data + 6);
    header->used_size = be32(data + 8);
    header->record_count = be32(data + 12);
    header->data_offset = be32(data + 16);
    record_count_dup = be16(data + 20);
    header->field_count = be16(data + 22);
    data_offset_dup = be32(data + 24);

    if (header->version != 1)
        return false;

    if (header->used_size > size)
        return false;

    if (record_count_dup != (uint16_t)(header->record_count & 0xFFFFu))
        return false;

    if (header->field_count == 0)
        return false;

    if (header->data_offset > header->used_size)
        return false;

    if (data_offset_dup != header->data_offset)
        return false;

    return true;
}

static bool parse_fields(const uint8_t*    data,
                         size_t            size,
                         uint16_t          field_count,
                         struct flr_field* fields) {
    size_t offset = FLR_HEADER_SIZE;
    size_t total_size = (size_t)field_count * FLR_FIELD_DESC_SIZE;

    if (offset + total_size > size)
        return false;

    for (uint16_t index = 0; index < field_count; index++) {
        fields[index].display_order = be16(data + offset);
        copy_field_name(fields[index].name,
                        sizeof(fields[index].name),
                        data + offset + 16);
        fields[index].uses_leading_zero_padding = false;
        offset += FLR_FIELD_DESC_SIZE;
    }

    return true;
}

static void build_field_output_order(const struct flr_field* fields,
                                     uint16_t                field_count,
                                     uint16_t*               output_order) {
    for (uint16_t index = 0; index < field_count; index++)
        output_order[index] = index;

    for (uint16_t index = 1; index < field_count; index++) {
        uint16_t current = output_order[index];
        uint16_t insert_at = index;

        while (insert_at > 0) {
            uint16_t previous = output_order[insert_at - 1];

            if (fields[previous].display_order < fields[current].display_order)
                break;

            if (fields[previous].display_order == fields[current].display_order && previous < current)
                break;

            output_order[insert_at] = previous;
            insert_at--;
        }

        output_order[insert_at] = current;
    }
}

static bool get_record_field_bounds(size_t         record_start,
                                    uint16_t       record_length,
                                    uint16_t       field_index,
                                    uint16_t       field_count,
                                    const uint8_t* data,
                                    size_t*        field_start_out,
                                    size_t*        field_end_out) {
    size_t   field_offset_pos = record_start + 4u + ((size_t)field_index * 2u);
    uint16_t field_offset = be16(data + field_offset_pos);
    uint16_t next_offset = record_length;

    if (field_offset >= record_length)
        return false;

    if (field_index + 1 < field_count)
        next_offset = be16(data + field_offset_pos + 2);

    if (next_offset < field_offset || next_offset > record_length)
        return false;

    *field_start_out = record_start + field_offset;
    *field_end_out = record_start + next_offset;
    return true;
}

static int compare_natural_bytes(const uint8_t* lhs,
                                 size_t         lhs_length,
                                 const uint8_t* rhs,
                                 size_t         rhs_length) {
    size_t lhs_pos = 0;
    size_t rhs_pos = 0;

    while (lhs_pos < lhs_length && rhs_pos < rhs_length) {
        if (app_is_ascii_digit(lhs[lhs_pos]) && app_is_ascii_digit(rhs[rhs_pos])) {
            size_t lhs_run_start = lhs_pos;
            size_t rhs_run_start = rhs_pos;
            size_t lhs_sig_start;
            size_t rhs_sig_start;
            size_t lhs_sig_length;
            size_t rhs_sig_length;

            while (lhs_pos < lhs_length && lhs[lhs_pos] == '0')
                lhs_pos++;
            while (rhs_pos < rhs_length && rhs[rhs_pos] == '0')
                rhs_pos++;

            lhs_sig_start = lhs_pos;
            rhs_sig_start = rhs_pos;

            while (lhs_pos < lhs_length && app_is_ascii_digit(lhs[lhs_pos]))
                lhs_pos++;
            while (rhs_pos < rhs_length && app_is_ascii_digit(rhs[rhs_pos]))
                rhs_pos++;

            lhs_sig_length = lhs_pos - lhs_sig_start;
            rhs_sig_length = rhs_pos - rhs_sig_start;

            if (lhs_sig_length == 0)
                lhs_sig_length = 1;
            if (rhs_sig_length == 0)
                rhs_sig_length = 1;

            if (lhs_sig_length != rhs_sig_length)
                return lhs_sig_length < rhs_sig_length ? -1 : 1;

            for (size_t index = 0; index < lhs_sig_length; index++) {
                uint8_t lhs_byte = lhs[lhs_sig_start + index];
                uint8_t rhs_byte = rhs[rhs_sig_start + index];

                if (lhs_pos == lhs_sig_start && index == 0)
                    lhs_byte = '0';
                if (rhs_pos == rhs_sig_start && index == 0)
                    rhs_byte = '0';

                if (lhs_byte != rhs_byte)
                    return lhs_byte < rhs_byte ? -1 : 1;
            }

            if ((lhs_pos - lhs_run_start) != (rhs_pos - rhs_run_start))
                return (lhs_pos - lhs_run_start) < (rhs_pos - rhs_run_start) ? -1 : 1;

            continue;
        }

        if (app_ascii_lower(lhs[lhs_pos]) != app_ascii_lower(rhs[rhs_pos]))
            return app_ascii_lower(lhs[lhs_pos]) < app_ascii_lower(rhs[rhs_pos]) ? -1 : 1;

        lhs_pos++;
        rhs_pos++;
    }

    if (lhs_length == rhs_length)
        return 0;

    return lhs_length < rhs_length ? -1 : 1;
}

static int compare_record_refs(const struct flr_record_ref* lhs,
                               const struct flr_record_ref* rhs,
                               const uint8_t*               data,
                               uint16_t                     field_count,
                               uint16_t                     sort_field_index,
                               const struct flr_field*      fields) {
    size_t lhs_field_start;
    size_t lhs_field_end;
    size_t lhs_value_start;
    size_t lhs_value_end;
    size_t rhs_field_start;
    size_t rhs_field_end;
    size_t rhs_value_start;
    size_t rhs_value_end;
    int    result;

    if (!get_record_field_bounds(lhs->start,
                                 lhs->length,
                                 sort_field_index,
                                 field_count,
                                 data,
                                 &lhs_field_start,
                                 &lhs_field_end) ||
        !get_field_value_bounds(data,
                                lhs_field_start,
                                lhs_field_end,
                                fields[sort_field_index].uses_leading_zero_padding,
                                &lhs_value_start,
                                &lhs_value_end) ||
        !get_record_field_bounds(rhs->start,
                                 rhs->length,
                                 sort_field_index,
                                 field_count,
                                 data,
                                 &rhs_field_start,
                                 &rhs_field_end) ||
        !get_field_value_bounds(data,
                                rhs_field_start,
                                rhs_field_end,
                                fields[sort_field_index].uses_leading_zero_padding,
                                &rhs_value_start,
                                &rhs_value_end)) {
        return lhs->start < rhs->start ? -1 : (lhs->start > rhs->start ? 1 : 0);
    }

    result = compare_natural_bytes(data + lhs_value_start,
                                   lhs_value_end - lhs_value_start,
                                   data + rhs_value_start,
                                   rhs_value_end - rhs_value_start);
    if (result != 0)
        return result;

    return lhs->start < rhs->start ? -1 : (lhs->start > rhs->start ? 1 : 0);
}

static void sort_record_refs(struct flr_record_ref*  records,
                             uint32_t                record_count,
                             const uint8_t*          data,
                             uint16_t                field_count,
                             uint16_t                sort_field_index,
                             const struct flr_field* fields) {
    for (uint32_t index = 1; index < record_count; index++) {
        struct flr_record_ref current = records[index];
        uint32_t              insert_at = index;

        while (insert_at > 0 &&
               compare_record_refs(&records[insert_at - 1],
                                   &current,
                                   data,
                                   field_count,
                                   sort_field_index,
                                   fields) > 0) {
            records[insert_at] = records[insert_at - 1];
            insert_at--;
        }

        records[insert_at] = current;
    }
}

static bool find_cstring_end(const uint8_t* data,
                             size_t         start,
                             size_t         limit,
                             size_t*        end_out) {
    for (size_t pos = start; pos < limit; pos++) {
        if (data[pos] == 0x00) {
            *end_out = pos;
            return true;
        }
    }

    return false;
}

static uint32_t amigapl_to_unicode(uint8_t byte) {
    switch (byte) {
        case 0xC2:
            return 0x0104;
        case 0xCA:
            return 0x0106;
        case 0xCB:
            return 0x0118;
        case 0xCE:
            return 0x0141;
        case 0xCF:
            return 0x0143;
        case 0xD3:
            return 0x00D3;
        case 0xD4:
            return 0x015A;
        case 0xDA:
            return 0x0179;
        case 0xDB:
            return 0x017B;
        case 0xE2:
            return 0x0105;
        case 0xEA:
            return 0x0107;
        case 0xEB:
            return 0x0119;
        case 0xEE:
            return 0x0142;
        case 0xEF:
            return 0x0144;
        case 0xF3:
            return 0x00F3;
        case 0xF4:
            return 0x015B;
        case 0xFA:
            return 0x017A;
        case 0xFB:
            return 0x017C;
        default:
            return byte;
    }
}

static bool write_utf8_codepoint(app_output out, uint32_t codepoint) {
    uint8_t bytes[3];

    if (codepoint < 0x80) {
        bytes[0] = (uint8_t)codepoint;
        return app_write_all(out, bytes, 1);
    }

    if (codepoint < 0x800) {
        bytes[0] = (uint8_t)(0xC0 | (codepoint >> 6));
        bytes[1] = (uint8_t)(0x80 | (codepoint & 0x3F));
        return app_write_all(out, bytes, 2);
    }

    bytes[0] = (uint8_t)(0xE0 | (codepoint >> 12));
    bytes[1] = (uint8_t)(0x80 | ((codepoint >> 6) & 0x3F));
    bytes[2] = (uint8_t)(0x80 | (codepoint & 0x3F));
    return app_write_all(out, bytes, 3);
}

static bool get_field_value_bounds(const uint8_t* data,
                                   size_t         field_start,
                                   size_t         field_end,
                                   bool           uses_leading_zero_padding,
                                   size_t*        value_start_out,
                                   size_t*        value_end_out) {
    size_t value_start = field_start;
    size_t value_end;

    if (uses_leading_zero_padding) {
        if (field_start < field_end && data[field_start] == 0x00) {
            *value_start_out = field_end;
            *value_end_out = field_end;
            return true;
        }

        value_start = field_start;
        if (!find_cstring_end(data, value_start, field_end, &value_end))
            value_end = field_end;

        trim_space_bounds(data, &value_start, &value_end);
        if (!has_printable_or_extended_bytes(data, value_start, value_end)) {
            *value_start_out = field_end;
            *value_end_out = field_end;
            return true;
        }
    } else {
        value_start = field_start;
        if (!find_cstring_end(data, field_start, field_end, &value_end))
            value_end = field_end;
    }

    *value_start_out = value_start;
    *value_end_out = value_end;
    return true;
}

static bool detect_field_storage_modes(const uint8_t*               data,
                                       size_t                       used_size,
                                       const struct flr_record_run* record_runs,
                                       uint32_t                     record_run_count,
                                       uint16_t                     field_count,
                                       struct flr_field*            fields) {
    uint32_t* leading_with_text = app_calloc(field_count, sizeof(*leading_with_text));
    uint32_t* normal = app_calloc(field_count, sizeof(*normal));

    if (!leading_with_text || !normal) {
        app_free(leading_with_text);
        app_free(normal);
        return false;
    }

    for (uint32_t run_index = 0; run_index < record_run_count; run_index++) {
        size_t record_start = record_runs[run_index].start;

        for (uint32_t record_index = 0; record_index < record_runs[run_index].count; record_index++) {
            uint16_t record_length;

            if (!is_valid_record(data, used_size, record_start, field_count, &record_length)) {
                app_free(leading_with_text);
                app_free(normal);
                return false;
            }

            for (uint16_t field_index = 0; field_index < field_count; field_index++) {
                size_t   field_offset_pos = record_start + 4u + ((size_t)field_index * 2u);
                uint16_t field_offset = be16(data + field_offset_pos);
                uint16_t next_offset = record_length;
                size_t   field_start;
                size_t   field_end;
                size_t   scan;

                if (field_index + 1 < field_count)
                    next_offset = be16(data + field_offset_pos + 2);

                field_start = record_start + field_offset;
                field_end = record_start + next_offset;

                if (field_start >= field_end)
                    continue;

                if (data[field_start] != 0x00) {
                    normal[field_index]++;
                    continue;
                }

                scan = field_start;
                while (scan < field_end && data[scan] == 0x00)
                    scan++;

                if (scan < field_end)
                    leading_with_text[field_index]++;
            }

            record_start += record_length;
        }
    }

    for (uint16_t field_index = 0; field_index < field_count; field_index++) {
        fields[field_index].uses_leading_zero_padding =
            leading_with_text[field_index] > normal[field_index] &&
            normal[field_index] > 0;
    }

    app_free(leading_with_text);
    app_free(normal);
    return true;
}

static bool is_valid_record(const uint8_t* data,
                            size_t         used_size,
                            size_t         start,
                            uint16_t       field_count,
                            uint16_t*      length_out) {
    size_t   header_size = 4u + ((size_t)field_count * 2u);
    size_t   record_end;
    uint16_t length;

    if (start + header_size > used_size)
        return false;

    length = be16(data + start);
    if (length < header_size + 1)
        return false;

    record_end = start + length;
    if (record_end > used_size)
        return false;

    if (be16(data + start + 2) != 0)
        return false;

    if (be16(data + start + 4) != header_size)
        return false;

    for (uint16_t index = 0; index < field_count; index++) {
        size_t   field_offset_pos = start + 4u + ((size_t)index * 2u);
        uint16_t field_offset = be16(data + field_offset_pos);
        uint16_t next_offset = length;

        if (field_offset < header_size || field_offset >= length)
            return false;

        if (index + 1 < field_count) {
            next_offset = be16(data + field_offset_pos + 2);
            if (next_offset < field_offset || next_offset > length)
                return false;
        }
    }

    *length_out = length;
    return true;
}

static bool find_record_runs(const uint8_t*         data,
                             size_t                 used_size,
                             uint32_t               data_size,
                             uint16_t               field_count,
                             uint32_t               record_count_limit,
                             struct flr_record_run* record_runs,
                             uint32_t               record_run_capacity,
                             uint32_t*              record_run_count_out,
                             uint32_t*              record_count_out) {
    size_t   pos;
    uint32_t run_count = 0;
    uint32_t total_count = 0;

    if (data_size > used_size)
        return false;

    if (record_count_limit == 0) {
        *record_run_count_out = 0;
        *record_count_out = 0;
        return true;
    }

    pos = used_size - data_size;

    while (pos < used_size && total_count < record_count_limit) {
        uint16_t record_length;

        if (!is_valid_record(data, used_size, pos, field_count, &record_length)) {
            pos++;
            continue;
        }

        if (run_count >= record_run_capacity)
            return false;

        record_runs[run_count].start = pos;
        record_runs[run_count].count = 0;

        while (total_count < record_count_limit &&
               is_valid_record(data, used_size, pos, field_count, &record_length)) {
            pos += record_length;
            record_runs[run_count].count++;
            total_count++;
        }

        run_count++;
    }

    *record_run_count_out = run_count;
    *record_count_out = total_count;
    return total_count > 0;
}

static bool write_csv_field(app_output out, const uint8_t* data, size_t start, size_t end) {
    if (!app_write_char(out, '"'))
        return false;

    for (size_t pos = start; pos < end; pos++) {
        if (data[pos] == '"') {
            if (!app_write_char(out, '"') || !app_write_char(out, '"'))
                return false;
            continue;
        }

        if (!write_utf8_codepoint(out, amigapl_to_unicode(data[pos])))
            return false;
    }

    return app_write_char(out, '"');
}

static bool write_text_bytes(app_output out, const uint8_t* data, size_t length) {
    for (size_t pos = 0; pos < length; pos++) {
        if (!write_utf8_codepoint(out, amigapl_to_unicode(data[pos])))
            return false;
    }

    return true;
}

static void print_conversion_summary(const struct flr_db_name_info* db_name,
                                     uint16_t                       field_count,
                                     uint32_t                       converted_records,
                                     uint32_t                       total_records,
                                     uint32_t                       error_count) {
    app_output stdout_handle = APP_STDOUT;
    uint32_t percent = 100;

    if (!app_output_valid(stdout_handle))
        return;

    if (total_records != 0)
        percent = (converted_records * 100u) / total_records;

    app_write_colored(stdout_handle, CLR_BRIGHT_WHITE, "Database title: ");
    if (db_name->current_length > 0) {
        if (!write_text_bytes(stdout_handle, db_name->current, db_name->current_length))
            return;
    } else if (!app_write_cstring(stdout_handle, "(unknown)")) {
        return;
    }

    if (!app_write_char(stdout_handle, '\n'))
        return;

    if (db_name->has_previous) {
        app_write_colored(stdout_handle, CLR_BRIGHT_WHITE, "Previous db name: ");
        if (
            !app_write_repeated_char(stdout_handle, '_', db_name->current_length) ||
            !write_text_bytes(stdout_handle,
                              db_name->previous_tail,
                              db_name->previous_tail_length) ||
            !app_write_char(stdout_handle, '\n'))
            return;
    }

    app_write_colored(stdout_handle, CLR_BRIGHT_WHITE, "Columns: ");
    if (
        !app_write_uint32(stdout_handle, field_count) ||
        !app_write_char(stdout_handle, '\n') ||
        !app_write_cstring(stdout_handle, app_color(CLR_GREEN)) ||
        !app_write_cstring(stdout_handle, "Converted ") ||
        !app_write_uint32(stdout_handle, converted_records) ||
        !app_write_char(stdout_handle, '/') ||
        !app_write_uint32(stdout_handle, total_records) ||
        !app_write_cstring(stdout_handle, " (") ||
        !app_write_uint32(stdout_handle, percent) ||
        !app_write_cstring(stdout_handle, "%)") ||
        !app_write_cstring(stdout_handle, app_color(CLR_RESET)) ||
        !app_write_char(stdout_handle, '\n'))
        return;

    if (error_count > 0) {
        if (!app_write_cstring(stdout_handle, app_color(CLR_RED)) ||
            !app_write_cstring(stdout_handle, "Errors: ") ||
            !app_write_uint32(stdout_handle, error_count) ||
            !app_write_cstring(stdout_handle, app_color(CLR_RESET)) ||
            !app_write_char(stdout_handle, '\n'))
            return;
    }
}

static int run_converter(const char* input_path,
                         const char* output_path,
                         uint16_t    sort_by_col_idx) {
    struct flr_header       header;
    struct flr_field*       fields = NULL;
    uint16_t*               field_output_order = NULL;
    struct flr_record_ref*  records = NULL;
    struct flr_db_name_info db_name = {0};
    struct flr_record_run   record_runs[FLR_RECORD_RUN_CAPACITY];
    uint8_t*                data = NULL;
    char*                   derived_output_path = NULL;
    const char*             resolved_output_path = output_path;
    app_output              out = APP_INVALID_OUTPUT;
    size_t                  size;
    uint32_t                record_run_count = 0;
    uint32_t                detected_record_count = 0;
    uint32_t                converted_records = 0;
    uint32_t                error_count = 0;
    bool                    summary_ready = false;
    int                     exit_code = 1;

    if (!read_entire_file(input_path, &data, &size)) {
        app_print_stderr("Failed to read input file\n");
        goto cleanup;
    }

    if (!parse_header(data, size, &header)) {
        app_print_stderr("Unsupported or invalid FLR header\n");
        goto cleanup;
    }

    extract_db_name_info(data, header.used_size, &db_name);
    summary_ready = true;

    fields = app_calloc(header.field_count, sizeof(*fields));
    if (!fields) {
        app_print_stderr("Out of memory\n");
        goto cleanup;
    }

    if (!parse_fields(data, header.used_size, header.field_count, fields)) {
        app_print_stderr("Failed to parse field descriptors\n");
        goto cleanup;
    }

    field_output_order = app_calloc(header.field_count, sizeof(*field_output_order));
    if (!field_output_order) {
        app_print_stderr("Out of memory\n");
        goto cleanup;
    }

    build_field_output_order(fields, header.field_count, field_output_order);

    if (sort_by_col_idx == 0 || sort_by_col_idx > header.field_count) {
        app_print_stderr("Invalid sort column index\n");
        goto cleanup;
    }

    if (!find_record_runs(data,
                          header.used_size,
                          header.data_offset,
                          header.field_count,
                          header.record_count,
                          record_runs,
                          FLR_RECORD_RUN_CAPACITY,
                          &record_run_count,
                          &detected_record_count)) {
        app_print_stderr("Failed to locate record data\n");
        goto cleanup;
    }

    if (detected_record_count < header.record_count)
        error_count += header.record_count - detected_record_count;

    if (!detect_field_storage_modes(data,
                                    header.used_size,
                                    record_runs,
                                    record_run_count,
                                    header.field_count,
                                    fields)) {
        app_print_stderr("Failed to classify field storage modes\n");
        goto cleanup;
    }

    records = app_calloc(detected_record_count, sizeof(*records));
    if (!records) {
        app_print_stderr("Out of memory\n");
        goto cleanup;
    }

    if (detected_record_count > 0) {
        uint32_t record_write_index = 0;

        for (uint32_t run_index = 0; run_index < record_run_count; run_index++) {
            size_t record_start = record_runs[run_index].start;

            for (uint32_t record_index = 0; record_index < record_runs[run_index].count; record_index++) {
                uint16_t record_length;

                if (!is_valid_record(data,
                                     header.used_size,
                                     record_start,
                                     header.field_count,
                                     &record_length)) {
                    error_count++;
                    app_print_stderr("Invalid record encountered\n");
                    goto cleanup;
                }

                records[record_write_index].start = record_start;
                records[record_write_index].length = record_length;
                record_write_index++;
                record_start += record_length;
            }
        }

        sort_record_refs(records,
                         detected_record_count,
                         data,
                         header.field_count,
                         field_output_order[sort_by_col_idx - 1],
                         fields);
    }

    if (!resolved_output_path || resolved_output_path[0] == '\0') {
        derived_output_path = build_default_output_path(input_path);
        if (!derived_output_path) {
            app_print_stderr("Out of memory\n");
            goto cleanup;
        }

        resolved_output_path = derived_output_path;
    }

    out = open_output_file(resolved_output_path);
    if (!app_output_valid(out)) {
        app_print_stderr("Failed to open output file\n");
        goto cleanup;
    }

    for (uint16_t index = 0; index < header.field_count; index++) {
        uint16_t field_index = field_output_order[index];

        if (!write_csv_field(out,
                             (const uint8_t*)fields[field_index].name,
                             0,
                             app_strlen(fields[field_index].name)) ||
            !app_write_char(out, (index + 1 < header.field_count) ? ',' : '\n')) {
            app_print_stderr("Failed to write CSV header\n");
            goto cleanup;
        }
    }

    for (uint32_t record_index = 0; record_index < detected_record_count; record_index++) {
        size_t   record_start = records[record_index].start;
        uint16_t record_length = records[record_index].length;

        for (uint16_t output_index = 0; output_index < header.field_count; output_index++) {
            uint16_t field_index = field_output_order[output_index];
            size_t   field_start;
            size_t   field_end;
            size_t   value_start;
            size_t   value_end;

            if (!get_record_field_bounds(record_start,
                                         record_length,
                                         field_index,
                                         header.field_count,
                                         data,
                                         &field_start,
                                         &field_end)) {
                error_count++;
                app_print_stderr("Failed to decode field\n");
                goto cleanup;
            }

            if (!get_field_value_bounds(data,
                                        field_start,
                                        field_end,
                                        fields[field_index].uses_leading_zero_padding,
                                        &value_start,
                                        &value_end)) {
                error_count++;
                app_print_stderr("Failed to decode field\n");
                goto cleanup;
            }

            if (!write_csv_field(out, data, value_start, value_end) ||
                !app_write_char(out, (output_index + 1 < header.field_count) ? ',' : '\n')) {
                error_count++;
                app_print_stderr("Failed to write CSV data\n");
                goto cleanup;
            }
        }

        converted_records++;
    }

    exit_code = 0;

cleanup:
    if (app_output_valid(out) && !close_output_file(out)) {
        app_print_stderr("Failed to close output file\n");
        exit_code = 1;
    }

    if (summary_ready && (exit_code == 0 || error_count > 0))
        print_conversion_summary(&db_name,
                                 header.field_count,
                                 converted_records,
                                 header.record_count,
                                 error_count);

    app_free(derived_output_path);
    app_free(records);
    app_free(field_output_order);
    app_free(fields);
    app_free(data);
    return exit_code;
}

static void print_version(void) {
    app_output out = APP_STDOUT;
    if (app_output_valid(out)) {
        app_write_cstring(out, FLR2CSV_VERSION_LINE);
        app_write_char(out, '\n');
    }
}

static void print_usage(void) {
    app_output err = APP_STDERR;

    if (!app_output_valid(err))
        return;

    app_write_colored(err, CLR_BRIGHT_BLUE,
                      " ___  _   ___ ___  ___\n"
                      "| _ \\/_\\ | __| _ \\/ __|\n"
                      "|  _/ _ \\| _||  _/ (_ |\n"
                      "|_|/_/ \\_\\_| |_|  \\___|.pl proudly presents\n\n");
    app_write_colored(err, CLR_YELLOW, FLR2CSV_VERSION_LINE ", MIT License\n");
    app_write_cstring(err,
                      "Vibe-coded by ZeeWolf (zeewolf16@gmail.com) of Polish Amiga Floppy "
                      "Preservation Group\n\n");
    app_write_colored(err, CLR_GREEN, "Convert Amiga FLR databases to CSV files !\n\n");

    app_write_cstring(err, "usage: flr2csv [switches] input.flr [output.csv]\n\n");
    app_write_colored(err, CLR_BRIGHT_WHITE, "Switches:\n\n");
    app_write_cstring(err,
                      "  --sort-by-col-idx N  sort records by output column N (default: 1)\n"
                      "  --color              force colorized output\n"
                      "  --no-color           disable ANSI colors (default: autodetection)\n"
                      "  --version            display version and build information\n"
                      "  --help, -h           display this help\n\n");
    app_write_colored(err, CLR_BRIGHT_WHITE, "Exit codes:\n\n");
    app_write_cstring(err,
                      "  0 - success\n"
                      "  1 - conversion or runtime failure\n"
                      "  2 - invalid arguments or usage error\n");
}

static int run_cli(int argc, char** argv) {
    const char* input_path = NULL;
    const char* output_path = NULL;
    uint16_t    sort_by_col_idx = 1;
    bool        show_help = false;
    bool        show_version = false;

    g_color_enabled = app_auto_detect_color();

    for (int index = 1; index < argc; index++) {
        const char* arg = argv[index];

        if (app_streq(arg, "--color")) {
            g_color_enabled = true;
        } else if (app_streq(arg, "--no-color")) {
            g_color_enabled = false;
        } else if (app_streq(arg, "--help") || app_streq(arg, "-h")) {
            show_help = true;
        } else if (app_streq(arg, "--version")) {
            show_version = true;
        } else if (app_streq(arg, "--sort-by-col-idx")) {
            if (++index >= argc || !app_parse_uint16(argv[index], &sort_by_col_idx)) {
                app_enable_ansi_colors();
                print_usage();
                return 2;
            }
        } else if (arg[0] == '-') {
            app_enable_ansi_colors();
            print_usage();
            return 2;
        } else if (!input_path) {
            input_path = arg;
        } else if (!output_path) {
            output_path = arg;
        } else {
            app_enable_ansi_colors();
            print_usage();
            return 2;
        }
    }

    app_enable_ansi_colors();

    if (show_help) {
        print_usage();
        return 0;
    }
    if (show_version && !input_path) {
        print_version();
        return 0;
    }
    if (!input_path || show_version) {
        print_usage();
        return 2;
    }

    return run_converter(input_path, output_path, sort_by_col_idx);
}

#ifndef NO_CRT
int main(int argc, char** argv) {
    return run_cli(argc, argv);
}
#else
static const char* skip_spaces(const char* text) {
    while (*text == ' ' || *text == '\t')
        text++;

    return text;
}

static const char* parse_command_line_arg(const char* cursor,
                                          char*       buffer,
                                          size_t      buffer_size,
                                          bool*       ok) {
    bool   in_quotes = false;
    size_t length = 0;

    cursor = skip_spaces(cursor);
    if (*cursor == '\0') {
        *ok = false;
        return cursor;
    }

    while (*cursor != '\0') {
        char ch = *cursor;

        if (ch == '"') {
            in_quotes = !in_quotes;
            cursor++;
            continue;
        }

        if (!in_quotes && (ch == ' ' || ch == '\t'))
            break;

        if (length + 1 >= buffer_size) {
            *ok = false;
            return cursor;
        }

        buffer[length++] = ch;
        cursor++;
    }

    buffer[length] = '\0';
    *ok = true;
    return skip_spaces(cursor);
}

void mainCRTStartup(void) {
    char*       arg_buffer = (char*)app_alloc(APP_ARG_CAPACITY * APP_MAX_ARGS, false);
    char*       argv[APP_MAX_ARGS];
    const char* cursor = GetCommandLineA();
    int         argc = 0;
    bool        ok;
    int         exit_code;

    if (!arg_buffer)
        ExitProcess(1);

    while (*skip_spaces(cursor) != '\0' && argc < APP_MAX_ARGS) {
        argv[argc] = arg_buffer + ((size_t)argc * APP_ARG_CAPACITY);
        cursor = parse_command_line_arg(cursor, argv[argc], APP_ARG_CAPACITY, &ok);
        if (!ok) {
            app_free(arg_buffer);
            ExitProcess(2);
        }
        argc++;
    }

    cursor = skip_spaces(cursor);
    if (*cursor != '\0') {
        g_color_enabled = app_auto_detect_color();
        app_enable_ansi_colors();
        print_usage();
        app_free(arg_buffer);
        ExitProcess(2);
    }

    exit_code = run_cli(argc, argv);
    app_free(arg_buffer);
    ExitProcess((UINT)exit_code);
}
#endif
