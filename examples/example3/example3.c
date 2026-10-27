/*
 * Long, ordinary C functions for whole-function disassembly and stepping.
 *
 * Build at -O0 to keep each processing stage visible. Loop iteration counts
 * affect execution time, not instruction count: the distinct stages below make
 * the function bodies long. Both inputs and intermediate samples stay in
 * 0..1023, and all buffers hold at most SAMPLE_CAPACITY elements.
 */
#include <stdint.h>
#include <stdio.h>

#define SAMPLE_CAPACITY 64
#define SAMPLE_MAX 1023
#define HISTOGRAM_BUCKETS 8

typedef struct {
    uint32_t minimum;
    uint32_t maximum;
    uint32_t total;
    uint32_t mean;
    uint32_t median;
    uint32_t mean_square;
    uint32_t above_mean;
    uint32_t below_mean;
    uint32_t rising_edges;
    uint32_t falling_edges;
    uint32_t unchanged_edges;
    uint32_t total_change;
    uint32_t peaks;
    uint32_t valleys;
    uint32_t longest_rise;
    uint32_t dominant_bucket;
    uint32_t checksum;
    uint32_t histogram[HISTOGRAM_BUCKETS];
} sample_report_t;

/**
 * Summarize a bounded series without modifying the original samples.
 *
 * Sorting uses local storage so the original ordering remains available for
 * edge/peak analysis. Integer means deliberately discard fractional parts.
 *
 * @param samples Read-only count-element array with values in 0..SAMPLE_MAX.
 * @param count Number of samples, from 1 through SAMPLE_CAPACITY.
 * @param report Caller-owned output, fully replaced with the resulting summary.
 */
void analyze_samples(const uint32_t *samples, size_t count, sample_report_t *report) {
    uint32_t sorted[SAMPLE_CAPACITY];
    uint32_t square_total = 0;
    uint32_t current_rise = 1;

    *report = (sample_report_t){0};
    report->minimum = samples[0];
    report->maximum = samples[0];
    report->longest_rise = 1;

    for (size_t i = 0; i < count; i++) {
        uint32_t value = samples[i];
        sorted[i] = value;
        report->total += value;
        square_total += value * value;
        report->histogram[value / 128]++;
        if (value < report->minimum)
            report->minimum = value;
        if (value > report->maximum)
            report->maximum = value;
    }
    report->mean = report->total / count;
    report->mean_square = square_total / count;

    for (size_t i = 1; i < count; i++) {
        uint32_t value = sorted[i];
        size_t position = i;
        while (position > 0 && sorted[position - 1] > value) {
            sorted[position] = sorted[position - 1];
            position--;
        }
        sorted[position] = value;
    }
    if (count % 2 == 0)
        report->median = (sorted[count / 2 - 1] + sorted[count / 2]) / 2;
    else
        report->median = sorted[count / 2];

    for (size_t i = 0; i < count; i++) {
        if (samples[i] > report->mean)
            report->above_mean++;
        else if (samples[i] < report->mean)
            report->below_mean++;
    }

    for (size_t i = 1; i < count; i++) {
        uint32_t previous = samples[i - 1];
        uint32_t value = samples[i];
        if (value > previous) {
            report->rising_edges++;
            report->total_change += value - previous;
            current_rise++;
        } else {
            if (value < previous) {
                report->falling_edges++;
                report->total_change += previous - value;
            } else {
                report->unchanged_edges++;
            }
            current_rise = 1;
        }
        if (current_rise > report->longest_rise)
            report->longest_rise = current_rise;
    }

    for (size_t i = 1; i + 1 < count; i++) {
        uint32_t previous = samples[i - 1];
        uint32_t value = samples[i];
        uint32_t next = samples[i + 1];
        if (value > previous && value > next)
            report->peaks++;
        if (value < previous && value < next)
            report->valleys++;
    }

    for (size_t bucket = 1; bucket < HISTOGRAM_BUCKETS; bucket++) {
        if (report->histogram[bucket] > report->histogram[report->dominant_bucket])
            report->dominant_bucket = bucket;
    }

    // Unsigned wraparound is intentional here; statistical totals above fit
    // uint32_t even for 64 samples at the maximum accepted value.
    report->checksum = 2166136261U;
    for (size_t i = 0; i < count; i++) {
        report->checksum ^= samples[i];
        report->checksum *= 16777619U;
    }
}

/**
 * Smooth, normalize, quantize, and sharpen a bounded sample series.
 *
 * Each stage consumes a complete snapshot of the preceding stage. This avoids
 * accidental feedback from already-written neighbors during a left-to-right
 * pass. The source may alias the destination: all original reads finish before
 * destination writes begin. Intermediate sums and signed contrasts fit int32_t.
 *
 * @param samples Read-only count-element array with values in 0..SAMPLE_MAX.
 * @param count Number of samples, from 1 through SAMPLE_CAPACITY.
 * @param output Caller-owned count-element destination, filled with 0..SAMPLE_MAX.
 */
void process_samples(const uint32_t *samples, size_t count, uint32_t *output) {
    uint32_t smoothed[SAMPLE_CAPACITY];
    uint32_t normalized[SAMPLE_CAPACITY];
    uint32_t quantized[SAMPLE_CAPACITY];
    uint32_t sharpened[SAMPLE_CAPACITY];

    // At the endpoints, average the available neighbors rather than padding
    // with artificial zeros that would pull the signal down.
    for (size_t i = 0; i < count; i++) {
        uint32_t total = samples[i];
        uint32_t neighbors = 1;
        if (i > 0) {
            total += samples[i - 1];
            neighbors++;
        }
        if (i + 1 < count) {
            total += samples[i + 1];
            neighbors++;
        }
        smoothed[i] = total / neighbors;
    }

    uint32_t minimum = smoothed[0];
    uint32_t maximum = smoothed[0];
    for (size_t i = 1; i < count; i++) {
        if (smoothed[i] < minimum)
            minimum = smoothed[i];
        if (smoothed[i] > maximum)
            maximum = smoothed[i];
    }
    uint32_t range = maximum - minimum;
    for (size_t i = 0; i < count; i++) {
        if (range == 0)
            normalized[i] = 0;
        else
            normalized[i] = (smoothed[i] - minimum) * SAMPLE_MAX / range;
    }

    // Round to 64-unit levels, then clamp the top level back to 1023.
    for (size_t i = 0; i < count; i++) {
        uint32_t value = ((normalized[i] + 32) / 64) * 64;
        if (value > SAMPLE_MAX)
            value = SAMPLE_MAX;
        quantized[i] = value;
    }

    for (size_t i = 0; i < count; i++) {
        uint32_t previous = quantized[i];
        uint32_t next = quantized[i];
        if (i > 0)
            previous = quantized[i - 1];
        if (i + 1 < count)
            next = quantized[i + 1];
        int32_t contrast = 2 * (int32_t)quantized[i] - (int32_t)previous - (int32_t)next;
        int32_t value = (int32_t)quantized[i] + contrast / 4;
        if (value < 0)
            value = 0;
        if (value > SAMPLE_MAX)
            value = SAMPLE_MAX;
        sharpened[i] = (uint32_t)value;
    }

    // Clamp each sample to within 256 units of the preceding sharpened sample.
    // Compare against the snapshot, so output changes do not feed back into it.
    output[0] = sharpened[0];
    for (size_t i = 1; i < count; i++) {
        uint32_t previous = sharpened[i - 1];
        uint32_t value = sharpened[i];
        if (value > previous && value - previous > 256)
            value = previous + 256;
        else if (value < previous && previous - value > 256)
            value = previous - 256;
        output[i] = value;
    }
}

/**
 * Print before/after statistics and samples from the long processing functions.
 *
 * @return Zero after successful output, or one if stdout reports a write error.
 */
int main(void) {
    const uint32_t samples[] = {
        90, 140, 210, 330, 500, 760, 900, 1023,
        870, 690, 480, 300, 170, 100, 70, 160,
        260, 420, 640, 810, 940, 860, 700, 520,
        380, 240, 130, 80, 190, 350, 570, 790
    };
    size_t count = sizeof(samples) / sizeof(samples[0]);
    uint32_t processed[SAMPLE_CAPACITY];
    sample_report_t before;
    sample_report_t after;

    analyze_samples(samples, count, &before);
    process_samples(samples, count, processed);
    analyze_samples(processed, count, &after);

    puts("                         original   processed");
    printf("minimum                 %9u   %9u\n", before.minimum, after.minimum);
    printf("maximum                 %9u   %9u\n", before.maximum, after.maximum);
    printf("total                   %9u   %9u\n", before.total, after.total);
    printf("integer mean            %9u   %9u\n", before.mean, after.mean);
    printf("median                  %9u   %9u\n", before.median, after.median);
    printf("mean square             %9u   %9u\n", before.mean_square, after.mean_square);
    printf("above mean              %9u   %9u\n", before.above_mean, after.above_mean);
    printf("below mean              %9u   %9u\n", before.below_mean, after.below_mean);
    printf("rising edges            %9u   %9u\n", before.rising_edges, after.rising_edges);
    printf("falling edges           %9u   %9u\n", before.falling_edges, after.falling_edges);
    printf("unchanged edges         %9u   %9u\n", before.unchanged_edges, after.unchanged_edges);
    printf("total absolute change   %9u   %9u\n", before.total_change, after.total_change);
    printf("peaks                   %9u   %9u\n", before.peaks, after.peaks);
    printf("valleys                 %9u   %9u\n", before.valleys, after.valleys);
    printf("longest rising run      %9u   %9u\n", before.longest_rise, after.longest_rise);
    printf("dominant bucket         %9u   %9u\n", before.dominant_bucket, after.dominant_bucket);
    printf("checksum                %08x    %08x\n", before.checksum, after.checksum);

    puts("\nHistogram (128-unit buckets):");
    for (size_t bucket = 0; bucket < HISTOGRAM_BUCKETS; bucket++) {
        printf("%3zu..%4zu: %2u -> %2u\n", bucket * 128, bucket * 128 + 127,
               before.histogram[bucket], after.histogram[bucket]);
    }
    puts("\nProcessed samples:");
    for (size_t i = 0; i < count; i++) {
        printf("%4u%c", processed[i], (i + 1) % 8 == 0 ? '\n' : ' ');
    }
    return ferror(stdout) ? 1 : 0;
}
