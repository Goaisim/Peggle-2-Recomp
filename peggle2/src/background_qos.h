#pragma once

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#endif

namespace peggle2 {
inline void ConfigureBackgroundThread() {
#ifdef _WIN32
  const HANDLE thread = GetCurrentThread();
  SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
#if defined(THREAD_POWER_THROTTLING_EXECUTION_SPEED)
  THREAD_POWER_THROTTLING_STATE qos{};
  qos.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
  qos.ControlMask = qos.StateMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
  SetThreadInformation(thread, ThreadPowerThrottling, &qos, sizeof(qos));
#endif
#elif defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0);
#endif
}
}  // namespace peggle2
