#pragma once

#include <glad/glad.h>
#include <array>
#include <cstdint>

// Timestamp pairs can be used inside an existing GL_TIME_ELAPSED query.
// Poll availability before requesting results. Never wait for the GPU.
class GpuPassTimer
{
public:
    struct Sample { double Milliseconds = 0.0; uint64_t Frame = 0; };
    void Init()
    {
        if (m_Initialized || !glQueryCounter || !glGetQueryObjectui64v) return;
        glGenQueries(static_cast<GLsizei>(m_Queries.size()), m_Queries.data());
        m_Initialized = true;
    }
    void Destroy()
    {
        if (m_Initialized) glDeleteQueries(static_cast<GLsizei>(m_Queries.size()), m_Queries.data());
        m_Queries.fill(0);
        m_Pending.fill(false);
        m_Initialized = false;
        m_Active = false;
    }
    bool Poll(Sample& sample)
    {
        if (!m_Initialized) return false;
        for (size_t i = 0; i < Slots; ++i)
        {
            if (!m_Pending[i]) continue;
            GLint ready = GL_FALSE;
            glGetQueryObjectiv(m_Queries[2*i+1], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) continue;
            GLuint64 a = 0, b = 0;
            glGetQueryObjectui64v(m_Queries[2*i], GL_QUERY_RESULT, &a);
            glGetQueryObjectui64v(m_Queries[2*i+1], GL_QUERY_RESULT, &b);
            m_Pending[i] = false;
            sample = { b >= a ? double(b-a) / 1000000.0 : 0.0, m_Frames[i] };
            return true;
        }
        return false;
    }
    void Begin(uint64_t frame)
    {
        if (!m_Initialized || m_Active) return;
        for (size_t n = 0; n < Slots; ++n)
        {
            size_t i = (m_Next + n) % Slots;
            if (m_Pending[i]) continue;
            m_Current = i;
            m_Frames[i] = frame;
            glQueryCounter(m_Queries[2*i], GL_TIMESTAMP);
            m_Active = true;
            return;
        }
    }
    void End()
    {
        if (!m_Active) return;
        glQueryCounter(m_Queries[2*m_Current+1], GL_TIMESTAMP);
        m_Pending[m_Current] = true;
        m_Next = (m_Current + 1) % Slots;
        m_Active = false;
    }
private:
    static constexpr size_t Slots = 8;
    std::array<GLuint, Slots*2> m_Queries{};
    std::array<bool, Slots> m_Pending{};
    std::array<uint64_t, Slots> m_Frames{};
    size_t m_Next = 0, m_Current = 0;
    bool m_Initialized = false, m_Active = false;
};
