#ifndef AV_QUEUE_H
#define AV_QUEUE_H
#include <mutex>
#include <memory>

enum class AVQueueMode { Fifo, Latest };

template <typename T>
class AVList
{
public:
    AVList() = default;
    explicit AVList(AVQueueMode mode, int capacity = 0) : mode_(mode), capacity_(capacity)
    {
    }
    ~AVList()
    {
        clear();
    }
    void push(T const& value)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (mode_ == AVQueueMode::Latest && tail_)
        {
            tail_->value = value;
            return;
        }
        if (capacity_ > 0 && size_ >= capacity_)
        {
            removeFront();
        }
        Node* node = new Node(value);
        if (tail_)
        {
            tail_->next = node;
            node->prev = tail_;
            tail_ = node;
        }
        else
        {
            head_ = tail_ = node;
        }
        ++size_;
    }

    bool pop(T& value)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!head_)
        {
            return false;
        }
        value = head_->value;
        removeFront();
        return true;
    }

    void clear()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        Node* node = head_;
        while (node)
        {
            Node* next = node->next;
            delete node;
            node = next;
        }
        head_ = tail_ = nullptr;
        size_ = 0;
    }
    bool empty() const
    {
        return size() == 0;
    }
    int size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return size_;
    }

private:
    struct Node
    {
        T value;
        Node* prev;
        Node* next;
        Node(T const& v) : value(v), prev(nullptr), next(nullptr)
        {
        }
    };

private:
    void removeFront()
    {
        Node* node = head_;
        head_ = node->next;
        if (head_)
        {
            head_->prev = nullptr;
        }
        else
        {
            tail_ = nullptr;
        }
        delete node;
        --size_;
    }

    const AVQueueMode mode_ = AVQueueMode::Fifo;
    const int capacity_ = 0;
    Node* head_ = nullptr;
    Node* tail_ = nullptr;
    int size_ = 0;
    mutable std::mutex mutex_;
};

template <typename T>
class AVQueue
{
public:
    AVQueue() = default;
    explicit AVQueue(AVQueueMode mode, int capacity = 0) : queue_(mode, capacity)
    {
    }
    void push(T packet)
    {
        queue_.push(packet);
    }
    bool pop(T& packet)
    {
        return queue_.pop(packet);
    }
    bool empty() const
    {
        return queue_.empty();
    }
    int size() const
    {
        return queue_.size();
    }
    void clear()
    {
        queue_.clear();
    }

protected:
    AVList<T> queue_;
};
#endif  // AV_QUEUE_H
