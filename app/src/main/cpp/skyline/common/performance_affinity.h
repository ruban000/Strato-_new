// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <sched.h>
#include <cstdio>

namespace skyline::performance {
    // Opt-in experiment. Respect the cpuset already granted by Android.
    inline bool PreferFastAllowedCores() {
        cpu_set_t allowed, fastest;
        CPU_ZERO(&allowed);
        CPU_ZERO(&fastest);
        if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
            return false;
        unsigned long maximum = 0;
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            if (!CPU_ISSET(cpu, &allowed)) continue;
            char path[128];
            std::snprintf(path, sizeof(path),
                "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
            auto *file = std::fopen(path, "r");
            if (!file) continue;
            unsigned long frequency = 0;
            const int read = std::fscanf(file, "%lu", &frequency);
            std::fclose(file);
            if (read != 1 || !frequency) continue;
            if (frequency > maximum) {
                maximum = frequency;
                CPU_ZERO(&fastest);
            }
            if (frequency == maximum) CPU_SET(cpu, &fastest);
        }
        return maximum && sched_setaffinity(0, sizeof(fastest), &fastest) == 0;
    }
}
