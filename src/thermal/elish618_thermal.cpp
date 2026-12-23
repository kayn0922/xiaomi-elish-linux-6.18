#include <android/binder_ibinder.h>
#include <android/binder_parcel_utils.h>
#include <android/log.h>
#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

extern "C" {
void AIBinder_markVintfStability(AIBinder* binder);
void ABinderProcess_startThreadPool();
binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);
}

namespace {
using std::string;
using ndk::SpAIBinder;
constexpr char kDescriptor[] = "android.hardware.thermal.IThermal";
constexpr char kHash[] = "76e77ca374a7860f09aeac48e98b2ec61f576767";
constexpr char kRoot[] = "/sys/class/thermal/";

// android.hardware.thermal AIDL v1。类型值与 CoolingType、TemperatureType 分开解释。
enum class Kind { Cooling, Temperature, Threshold };
enum Severity { None, Light, Moderate, Severe, Critical, Emergency, Shutdown, Levels };
using Thresholds = std::array<float, Levels>;

struct Sensor {
    string name, path;
    int type;
    bool cooling;
    Thresholds hot;
};

std::vector<Sensor> sensors;

int sensorType(const string& name, bool cooling) {
    if (cooling) {
        if (name.starts_with("cpufreq-cpu")) return 2;
        if (name.ends_with(".gpu")) return 3;
        if (name == "ath11k_thermal") return 6;
        return -1;
    }
    if (name.starts_with("cpu") || name.starts_with("cluster")) return 0;
    if (name.starts_with("gpu-")) return 1;
    if (name == "battery") return 2;
    if (name == "npu-thermal") return 9;
    if (name == "video-thermal" || name == "compute-thermal" || name == "mem-thermal" ||
        name == "camera-thermal" || name == "wlan-thermal" || name == "q6-hvx-thermal") return 13;
    return -1;
}

void discover() {
    DIR* directory = opendir(kRoot);
    if (!directory) return;
    while (auto* entry = readdir(directory)) {
        const string node = entry->d_name;
        bool cooling = node.starts_with("cooling_device");
        if (!cooling && !node.starts_with("thermal_zone")) continue;
        string base = kRoot + node + "/", name;
        if (!(std::ifstream(base + "type") >> name)) continue;
        int type = sensorType(name, cooling);
        if (type < 0) continue;
        Sensor sensor{name, base + (cooling ? "cur_state" : "temp"), type, cooling, {}};
        sensor.hot.fill(NAN);
        // 只解释内核实际提供的 trip，不向 policy 或 trip_point 写值。
        // critical 的关机动作仍由内核负责，不另造 Android SHUTDOWN 事件。
        for (int index = 0; !cooling; ++index) {
            string trip = base + "trip_point_" + std::to_string(index);
            string policy;
            int milli;
            if (!(std::ifstream(trip + "_type") >> policy)) break;
            if (!(std::ifstream(trip + "_temp") >> milli) || milli <= 0) continue;
            int level;
            if (policy == "passive") level = std::isnan(sensor.hot[Light]) ? Light : Moderate;
            else if (policy == "hot") level = Severe;
            else if (policy == "critical") level = Critical;
            else continue;
            sensor.hot[level] = milli / 1000.f;
        }
        sensors.push_back(sensor);
    }
    closedir(directory);
    // thermal_zone 编号取决于探测顺序，系统按名称和固定列表顺序跟踪传感器。
    std::sort(sensors.begin(), sensors.end(), [](const Sensor& left, const Sensor& right) {
        return left.name < right.name;
    });
}

struct Reading {
    const Sensor& sensor;
    int64_t raw = 0;
    float celsius = NAN;
    int level = None;

    bool read() {
        if (!(std::ifstream(sensor.path) >> raw)) return false;
        if (!sensor.cooling) {
            celsius = raw / 1000.f;
            for (int index = Light; index < Levels; ++index)
                if (celsius >= sensor.hot[index]) level = index;
        }
        return true;
    }

    binder_status_t write(AParcel* parcel, Kind kind) const {
        // 稳定 AIDL 的非空标记和字节长度均不可省略，数组元素和回调共用此格式。
        binder_status_t status = AParcel_writeInt32(parcel, 1);
        int start = AParcel_getDataPosition(parcel);
        if (!status) status = AParcel_writeInt32(parcel, 0);
        if (!status) status = AParcel_writeInt32(parcel, sensor.type);
        if (!status) status = ndk::AParcel_writeString(parcel, sensor.name);
        if (status) return status;
        if (kind == Kind::Cooling) {
            status = AParcel_writeInt64(parcel, raw);
        } else if (kind == Kind::Temperature) {
            status = AParcel_writeFloat(parcel, celsius);
            if (!status) status = AParcel_writeInt32(parcel, level);
        } else {
            Thresholds cold;
            cold.fill(NAN);
            status = AParcel_writeFloatArray(parcel, sensor.hot.data(), Levels);
            if (!status) status = AParcel_writeFloatArray(parcel, cold.data(), Levels);
        }
        int end = AParcel_getDataPosition(parcel);
        if (!status) status = AParcel_setDataPosition(parcel, start);
        if (!status) status = AParcel_writeInt32(parcel, end - start);
        if (!status) status = AParcel_setDataPosition(parcel, end);
        return status;
    }
};

struct Listener {
    SpAIBinder binder;
    bool filtered;
    int type;
};
std::mutex listenerLock;
std::vector<Listener> listeners;
AIBinder_Class* callbackClass;

binder_status_t reply(AParcel* out, binder_exception_t code = EX_NONE, const char* message = "") {
    auto status = code == EX_NONE ? ndk::ScopedAStatus::ok() :
        ndk::ScopedAStatus::fromExceptionCodeWithMessage(code, message);
    return AParcel_writeStatusHeader(out, status.get());
}

binder_status_t transact(AIBinder*, transaction_code_t code, const AParcel* in, AParcel* out) {
    if (code == 16777215 || code == 16777214) {
        auto status = reply(out);
        if (status) return status;
        return code == 16777215 ? AParcel_writeInt32(out, 1) : AParcel_writeString(out, kHash, 40);
    }
    if (code < 1 || code > 9) return STATUS_UNKNOWN_TRANSACTION;
    int32_t type = -1;
    if (code >= 7) {
        SpAIBinder callback;
        if (ndk::AParcel_readNullableStrongBinder(in, &callback) != STATUS_OK || !callback.get() ||
            !AIBinder_associateClass(callback.get(), callbackClass))
            return reply(out, EX_ILLEGAL_ARGUMENT, "Invalid thermal callback");
        if (code == 8 && AParcel_readInt32(in, &type)) return STATUS_BAD_VALUE;
        std::lock_guard guard(listenerLock);
        auto found = std::find_if(listeners.begin(), listeners.end(), [&](const Listener& item) {
            return item.binder.get() == callback.get();
        });
        if (code == 9) {
            if (found == listeners.end()) return reply(out, EX_ILLEGAL_ARGUMENT, "Not registered");
            listeners.erase(found);
        } else {
            if (found != listeners.end()) return reply(out, EX_ILLEGAL_ARGUMENT, "Already registered");
            listeners.push_back({callback, code == 8, type});
        }
        return reply(out);
    }
    // v1 前六项按冷却设备、温度、静态阈值排列，偶数项附带类型过滤。
    const Kind kind = static_cast<Kind>((code - 1) / 2);
    if (!(code & 1) && AParcel_readInt32(in, &type)) return STATUS_BAD_VALUE;
    std::vector<Reading> values;
    for (const auto& sensor : sensors) {
        if (sensor.cooling != (kind == Kind::Cooling) || (!(code & 1) && type != sensor.type)) continue;
        Reading sample{sensor};
        // AIDL 约定不可用的温度为 NaN，保留列表顺序及其他有效温区。
        // 冷却状态是整数，没有 NaN，不能把读取失败伪装成未限频。
        if (kind != Kind::Threshold && !sample.read() && sensor.cooling)
            return reply(out, EX_ILLEGAL_STATE, sensor.name.c_str());
        values.push_back(sample);
    }
    auto status = reply(out);
    if (!status) status = AParcel_writeInt32(out, values.size());
    for (const auto& value : values) {
        if (status) break;
        status = value.write(out, kind);
    }
    return status;
}

[[noreturn]] void monitor() {
    std::map<string, int> previous;
    for (;;) {
        sleep(2);
        std::vector<Listener> targets;
        {
            std::lock_guard guard(listenerLock);
            std::erase_if(listeners, [](const Listener& item) { return !AIBinder_isAlive(item.binder.get()); });
            targets = listeners;
        }
        if (targets.empty()) continue;
        for (const auto& sensor : sensors) {
            // 没有 trip 的温区不会产生等级变化，按需查询即可，避免定时访问电量计。
            if (sensor.cooling || std::none_of(sensor.hot.begin(), sensor.hot.end(),
                    [](float limit) { return std::isfinite(limit); })) continue;
            Reading sample{sensor};
            if (!sample.read() || previous[sensor.name] == sample.level) continue;
            previous[sensor.name] = sample.level;
            // 通知只在等级变化时发送，不持有监听器锁进入远程服务。
            for (const auto& target : targets) {
                if (target.filtered && target.type != sensor.type) continue;
                ndk::ScopedAParcel input, output;
                if (AIBinder_prepareTransaction(target.binder.get(), input.getR()) ||
                    sample.write(input.get(), Kind::Temperature) ||
                    AIBinder_transact(target.binder.get(), FIRST_CALL_TRANSACTION,
                                      input.getR(), output.getR(), FLAG_ONEWAY))
                    __android_log_print(ANDROID_LOG_WARN, "elish_thermal", "notify failed: %s", sensor.name.c_str());
            }
        }
    }
}
}  // namespace

int main(int argc, char** argv) {
    discover();
    if (sensors.empty()) return 1;
    if (argc == 2 && !strcmp(argv[1], "--probe")) {
        for (const auto& sensor : sensors) {
            Reading sample{sensor};
            if (!sample.read()) return 2;
            printf("%s %s raw=%lld status=%d\n", sensor.cooling ? "cooling" : "temperature",
                   sensor.name.c_str(), static_cast<long long>(sample.raw), sample.level);
        }
        return 0;
    }
    auto create = [](void* data) { return data; };
    auto destroy = [](void*) {};
    callbackClass = AIBinder_Class_define("android.hardware.thermal.IThermalChangedCallback",
        create, destroy, [](AIBinder*, transaction_code_t, const AParcel*, AParcel*) -> binder_status_t {
            return STATUS_UNKNOWN_TRANSACTION;
        });
    auto* serviceClass = AIBinder_Class_define(kDescriptor, create, destroy, transact);
    SpAIBinder service(AIBinder_new(serviceClass, nullptr));
    AIBinder_markVintfStability(service.get());
    ABinderProcess_startThreadPool();
    auto status = AServiceManager_addService(service.get(), "android.hardware.thermal.IThermal/default");
    __android_log_print(ANDROID_LOG_INFO, "elish_thermal", "nodes=%zu registration=%d", sensors.size(), status);
    if (status) return 3;
    monitor();
}
