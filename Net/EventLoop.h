#include "SelectTaskScheduler.h"
#include <vector>

class EventLoop
{
public:
    EventLoop(uint32_t num_threads = -1);
    ~EventLoop();
    EventLoop(EventLoop const&) = delete;
    EventLoop& operator=(EventLoop const&) = delete;
    std::shared_ptr<TaskScheduler> GetTaskScheduler();
    TimerId AddTimer(TimerEvent const& event, uint32_t msec);
    void RemoveTimer(TimerId timerId);
    void UpdateChannel(ChannelPtr channel);
    void RemoveChannel(ChannelPtr& channel);
    void Loop();
    // 等待调度线程退出，保留调度器供连接注销 Channel。
    void stopAndJoin();
    void Quit();

private:
    uint32_t num_threads_ = 1;
    uint32_t index_ = 1;
    std::vector<std::shared_ptr<TaskScheduler>> task_schedulers_;
    std::vector<std::shared_ptr<std::thread>> threads_;
};
