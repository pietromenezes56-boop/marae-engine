#include "JobSystem.h"

#include <algorithm>

JobSystem& JobSystem::Get()
{
    static JobSystem instance;
    return instance;
}

JobSystem::JobSystem()
{
    unsigned int cores = std::thread::hardware_concurrency();
    if (cores == 0)
        cores = 1;

    // Deixa a thread principal livre para finalizar o frame e evita exceder
    // o número de nucleos disponíveis. O limite de 8 reduz picos de RAM
    // (buffers de rasterizacao por thread) sem prejudicar o ganho de CPU.
    int workers = static_cast<int>(cores) - 1;
    workers = std::max(0, std::min(workers, 8));
    m_ThreadCount = workers;

    m_Workers.reserve(static_cast<size_t>(m_ThreadCount));
    for (int i = 0; i < m_ThreadCount; ++i)
        m_Workers.emplace_back(&JobSystem::WorkerLoop, this);
}

JobSystem::~JobSystem()
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Shutdown = true;
    }
    m_CvStart.notify_all();
    for (std::thread& worker : m_Workers)
    {
        if (worker.joinable())
            worker.join();
    }
}

void JobSystem::RunCurrentJob()
{
    std::function<void(size_t)> job;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        job = m_Job;
    }
    if (!job)
        return;

    for (;;)
    {
        const size_t index = m_NextIndex.fetch_add(1, std::memory_order_relaxed);
        if (index >= m_Count)
            break;
        job(index);
    }
}

void JobSystem::ParallelFor(size_t count, size_t minGrain, const std::function<void(size_t)>& fn)
{
    if (count == 0)
        return;

    if (m_ThreadCount <= 0 || count < minGrain)
    {
        for (size_t i = 0; i < count; ++i)
            fn(i);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Job = fn;
        m_Count = count;
        m_NextIndex.store(0, std::memory_order_relaxed);
        m_PendingWorkers = m_Workers.size();
        ++m_Generation;
    }
    m_CvStart.notify_all();

    // A thread chamadora tambem participa para nao ficar ociosa enquanto espera.
    RunCurrentJob();

    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        m_CvDone.wait(lock, [this] { return m_PendingWorkers == 0; });
        m_Job = nullptr;
    }
}

void JobSystem::WorkerLoop()
{
    unsigned int seenGeneration = 0;
    for (;;)
    {
        {
            std::unique_lock<std::mutex> lock(m_Mutex);
            m_CvStart.wait(lock, [this, &seenGeneration]
            {
                return m_Shutdown || m_Generation != seenGeneration;
            });
            if (m_Shutdown)
                return;
            seenGeneration = m_Generation;
        }

        RunCurrentJob();

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_PendingWorkers > 0 && --m_PendingWorkers == 0)
                m_CvDone.notify_all();
        }
    }
}
