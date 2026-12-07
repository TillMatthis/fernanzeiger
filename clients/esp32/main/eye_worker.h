// Paints the eyes on the P4's second core (docs/esp32-rendering.md): one FreeRTOS task pinned to
// core 1, below LVGL's priority, that runs one job at a time. The UI task hands it a job and picks
// the picture up on a later tick; it never waits for it.
#pragma once

#include <atomic>
#include <functional>
#include <utility>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fz/lv/native.h"

class CoreWorker : public fz::lv::Worker {
 public:
  // LVGL's task runs at 6 with no core affinity; the eyes give way to it.
  CoreWorker(int core = 1, UBaseType_t priority = 4) {
    xTaskCreatePinnedToCore(&CoreWorker::run, "fz_eyes", 8192, this, priority, &task_, core);
  }

  bool post(std::function<void()> job) override {
    if (busy_.load(std::memory_order_acquire) || task_ == nullptr) return false;
    job_ = std::move(job);
    busy_.store(true, std::memory_order_release);
    xTaskNotifyGive(task_);
    return true;
  }

  void wait() override {
    while (busy_.load(std::memory_order_acquire)) vTaskDelay(1);
  }

 private:
  static void run(void* arg) {
    auto* self = static_cast<CoreWorker*>(arg);
    for (;;) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      if (self->job_) self->job_();
      self->job_ = nullptr;
      self->busy_.store(false, std::memory_order_release);
    }
  }

  TaskHandle_t task_ = nullptr;
  std::function<void()> job_;
  std::atomic<bool> busy_{false};
};
