/*
 * SPDX-FileCopyrightText: 2016 The Android Open Source Project
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "ConsumerIrService.xiaomi_sdm660"

#include <aidl/android/hardware/ir/BnConsumerIr.h>
#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <hardware/consumerir.h>
#include <hardware/hardware.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace aidl::android::hardware::ir {

// The IR blaster is driven by a vendor consumerir HAL module, picked by the
// device node that exists: lirc (consumerir.lirc.sdm660) or SPI
// (consumerir.spi.sdm660, used by jasmine/wayne).
struct IrDevice {
    const char* name;
    const char* path;
};

static const IrDevice kDevices[] = {
        {"lirc", "/dev/lirc0"},
        {"spi", "/dev/spidev7.1"},
};

class ConsumerIr : public BnConsumerIr {
  public:
    ConsumerIr();
    ~ConsumerIr();

    ndk::ScopedAStatus getCarrierFreqs(std::vector<ConsumerIrFreqRange>* _aidl_return) override;
    ndk::ScopedAStatus transmit(int32_t carrierFreqHz, const std::vector<int32_t>& pattern) override;

  private:
    consumerir_device_t* mDevice = nullptr;
};

ConsumerIr::ConsumerIr() {
    for (const auto& [name, path] : kDevices) {
        if (access(path, F_OK) == -1) continue;

        const hw_module_t* module = nullptr;
        int ret = hw_get_module_by_class(CONSUMERIR_HARDWARE_MODULE_ID, name, &module);
        if (ret != 0) {
            LOG(ERROR) << "hw_get_module " CONSUMERIR_HARDWARE_MODULE_ID " (class " << name
                       << ") failed: " << ret;
            continue;
        }
        ret = module->methods->open(module, CONSUMERIR_TRANSMITTER,
                                    reinterpret_cast<hw_device_t**>(&mDevice));
        if (ret < 0) {
            LOG(ERROR) << "Can't open consumer IR transmitter (class " << name
                       << "), error: " << ret;
            mDevice = nullptr;
            continue;
        }
        LOG(INFO) << "Using consumer IR transmitter (class " << name << ")";
        break;
    }

    if (mDevice == nullptr) {
        LOG(FATAL) << "Could not find a working ConsumerIR HAL";
    }
}

ConsumerIr::~ConsumerIr() {
    if (mDevice == nullptr) return;
    mDevice->common.close(reinterpret_cast<hw_device_t*>(mDevice));
    mDevice = nullptr;
}

ndk::ScopedAStatus ConsumerIr::getCarrierFreqs(std::vector<ConsumerIrFreqRange>* _aidl_return) {
    _aidl_return->clear();

    int32_t len = mDevice->get_num_carrier_freqs(mDevice);
    if (len <= 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    std::vector<consumerir_freq_range_t> ranges(len);
    if (mDevice->get_carrier_freqs(mDevice, len, ranges.data()) < 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    for (const auto& range : ranges) {
        _aidl_return->push_back({.minHz = range.min, .maxHz = range.max});
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ConsumerIr::transmit(int32_t carrierFreqHz, const std::vector<int32_t>& pattern) {
    if (carrierFreqHz <= 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    if (mDevice->transmit(mDevice, carrierFreqHz, pattern.data(), pattern.size()) != 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::ir

int main() {
    using aidl::android::hardware::ir::ConsumerIr;

    ABinderProcess_setThreadPoolMaxThreadCount(0);

    auto ir = ndk::SharedRefBase::make<ConsumerIr>();
    const std::string instance = std::string(ConsumerIr::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(ir->asBinder().get(), instance.c_str()), STATUS_OK)
            << "Failed to register " << instance;

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // should not be reached
}
