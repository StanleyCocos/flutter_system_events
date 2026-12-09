#ifndef FLUTTER_PLUGIN_WMI_BRIGHTNESS_H_
#define FLUTTER_PLUGIN_WMI_BRIGHTNESS_H_

#include <windows.h>

#include <memory>
#include <optional>
#include <thread>

namespace flutter_system_events {

// Reads display brightness on a worker so WMI calls cannot stall Flutter's UI.
class WmiBrightnessWorker {
 public:
  struct Request {
    HWND window;
    WPARAM token;
  };

  WmiBrightnessWorker();
  ~WmiBrightnessWorker();

  void SetMonitor(std::optional<Request> monitor);
  void Read(Request request);
  void CancelReads();

  // The message carries the request token and a percentage or -1 on failure.
  static UINT Message();

 private:
  struct State;

  std::shared_ptr<State> state_;
  std::thread thread_;
};

}  // namespace flutter_system_events

#endif  // FLUTTER_PLUGIN_WMI_BRIGHTNESS_H_
