#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Pool de threads fixo e reutilizável da Marae Engine.
//
// Objetivo de leveza (CPU/RAM): as threads são criadas uma única vez e
// reutilizadas em todos os frames (sem criar/destruir threads por quadro),
// e o estado do pool é mínimo (um contador atômico de índice por trabalho).
// O acesso às tarefas é feito por índice atômico, evitando alocações por
// faixa e mantendo a divisão de trabalho determinóstica o suficiente para
// culling (onde cada índice escreve em um slot próprio, sem corrida).
class JobSystem
{
public:
    static JobSystem& Get();

    // Número de threads de trabalho (exclui a thread chamadora).
    int ThreadCount() const { return m_ThreadCount; }
    // Quantas threads participam de um ParallelFor (trabalhadores + chamadora).
    int TotalWorkers() const { return m_ThreadCount + 1; }

    // Executa fn(i) para todo i em [0, count).
    // Se count for pequeno (< minGrain) ou o pool tiver apenas a chamadora,
    // executa sequencialmente para não pagar o custo de sincronização.
    void ParallelFor(size_t count, size_t minGrain, const std::function<void(size_t)>& fn);

private:
    JobSystem();
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    void WorkerLoop();
    void RunCurrentJob();

    int m_ThreadCount = 0;
    std::vector<std::thread> m_Workers;

    std::mutex m_Mutex;
    std::condition_variable m_CvStart;
    std::condition_variable m_CvDone;

    std::function<void(size_t)> m_Job;
    size_t m_Count = 0;
    std::atomic<size_t> m_NextIndex{ 0 };
    size_t m_PendingWorkers = 0;
    unsigned int m_Generation = 0;
    bool m_Shutdown = false;
};
