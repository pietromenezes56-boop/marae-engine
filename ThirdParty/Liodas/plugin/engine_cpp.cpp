// Example Liodas plugin written in C++: a particle system for the
// "engine_cpp" module.
//
// Build with build_plugin_cpp.bat -> liodas_modules/engine_cpp/engine_cpp.dll
//
// This demonstrates what the C++ tier is for: real C++ containers and
// algorithms behind a foreign class, while Liodas keeps orchestration,
// game logic and UI. Same export convention as plugin/engine.c; see
// doc/plugins.md.
//
// Note: foreign objects are raw memory managed by the Liodas GC. The
// <allocate>/<finalize> pair must placement-new / destroy the C++ object.

#include <cmath>
#include <cstdio>
#include <new>
#include <vector>

#include "liodas_plugin.h"

class Particles
{
public:
  explicit Particles(size_t capacity)
      : _particles(capacity), _size(0), _time(0.0)
  {}

  void step(double dt)
  {
    for (size_t i = 0; i < _size; i++)
    {
      Particle& p = _particles[i];
      p.x += p.vx * dt;
      p.y += p.vy * dt;

      // Simple "physics": pull toward the origin and damp velocity.
      p.vx = (p.vx - p.x * 0.001 * dt) * 0.999;
      p.vy = (p.vy - p.y * 0.001 * dt) * 0.999;
    }
    _time += dt;
  }

  void add(double x, double y, double vx, double vy)
  {
    if (_size < _particles.size())
    {
      _particles[_size++] = {x, y, vx, vy};
    }
  }

  size_t count() const { return _size; }

  double kineticEnergy() const
  {
    double e = 0.0;
    for (size_t i = 0; i < _size; i++)
    {
      e += 0.5 * (_particles[i].vx * _particles[i].vx +
                  _particles[i].vy * _particles[i].vy);
    }
    return e;
  }

  double time() const { return _time; }

private:
  struct Particle { double x, y, vx, vy; };
  std::vector<Particle> _particles;
  size_t _size;
  double _time;
};

// <allocate>: raw foreign storage. The C++ object is constructed in new_.
LIODAS_PLUGIN_FN(liodasfc_engine_cpp_Particles)
{
  liodas::NewForeign<Particles>(vm);
}

// <finalize>: signature is void (*)(void*), so no LIODAS_PLUGIN_FN.
extern "C" LIODAS_PLUGIN_EXPORT void
liodasffd_engine_cpp_Particles(void* data)
{
  // Runs the C++ destructor so std::vector frees its buffer.
  static_cast<Particles*>(data)->~Particles();
}

// static new_(capacity)
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_s_new____)
{
  auto* p = liodas::NewForeign<Particles>(vm);
  new (p) Particles((size_t)lpNum(vm, 1));
}

// foreign step(dt)
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_step___)
{
  liodas::Foreign<Particles>(vm, 0)->step(lpNum(vm, 1));
  lpRetNull(vm);
}

// foreign add(x, y, vx, vy)
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_add_________)
{
  auto* p = liodas::Foreign<Particles>(vm, 0);
  p->add(lpNum(vm, 1), lpNum(vm, 2), lpNum(vm, 3), lpNum(vm, 4));
  lpRetNull(vm);
}

// foreign count()
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_count__)
{
  lpRetNum(vm, (double)liodas::Foreign<Particles>(vm, 0)->count());
}

// foreign kineticEnergy()
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_kineticEnergy__)
{
  lpRetNum(vm, liodas::Foreign<Particles>(vm, 0)->kineticEnergy());
}

// foreign time()
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_time__)
{
  lpRetNum(vm, liodas::Foreign<Particles>(vm, 0)->time());
}

// foreign toString()
LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_toString)
{
  auto* p = liodas::Foreign<Particles>(vm, 0);
  char buf[128];
  snprintf(buf, sizeof(buf), "Particles(count=%zu, t=%.2f)",
           p->count(), p->time());
  lpRetString(vm, buf);
}
