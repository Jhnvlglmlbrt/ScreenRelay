#pragma once
#include "routing.hpp"
#include <windows.h>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <memory>
struct Output { std::wstring label,id; bool main=false; };
std::vector<Output> outputs();
std::vector<relay::Window> windowsOn(HMONITOR target,DWORD tvRoot=0);
class Tracker {
    std::mutex lock;
    std::condition_variable cv;
    bool end=false;
    std::thread worker;
    std::shared_ptr<const relay::Snapshot> copy;
    ULONGLONG updated=0;
    void scan();
public:
    void start();
    void stop();
    ~Tracker() { stop(); }
    std::shared_ptr<const relay::Snapshot> latest();
};

std::set<relay::Name> gameChoices(HMONITOR target);
