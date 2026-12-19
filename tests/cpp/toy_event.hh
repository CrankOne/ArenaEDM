#pragma once

/// Hand-written toy EDM used by visitor and ROOT round-trip tests.
///
/// The types follow docs/examples/toy-event.yaml: shared hits, a union,
/// a linear sample vector, a fixed window, and a self-referential score.

#include "arenaedm/arenaedm.hh"

#include <functional>
#include <variant>

struct DetKey {
    int id;
    bool operator==(const DetKey & other) const { return id == other.id; }
};

namespace std {
template<>
struct hash<DetKey> {
    size_t operator()(const DetKey & key) const {
        return static_cast<size_t>(key.id);
    }
};
}  // namespace std

namespace toy {

struct Hit {
    DetKey id;
    double energy;
    Hit() : id{0}, energy(0) {}
    explicit Hit(arenaedm::LocalMemory &) : Hit() {}
};

struct Cluster {
    arenaedm::Map<DetKey, Hit, arenaedm::MapTag::sparse_ambig> hits;
    explicit Cluster(arenaedm::LocalMemory & lmem) : hits(lmem) {}
};

struct Score {
    arenaedm::mem::Ref<Score> parent;
    double value;
    Score() : value(0) {}
    explicit Score(arenaedm::LocalMemory &) : Score() {}
};

struct Raw {
    arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type samples;
    std::variant<std::monostate, arenaedm::mem::Ref<Hit>, arenaedm::mem::Ref<Cluster>> payload;
    float window[4];
    explicit Raw(arenaedm::LocalMemory & lmem) : samples(lmem) {
        window[0] = window[1] = window[2] = window[3] = 0;
    }
};

struct Event {
    int run;
    arenaedm::mem::Ref<Hit> truth;
    arenaedm::Map<DetKey, Hit, arenaedm::MapTag::sparse> hits;
    arenaedm::Map<DetKey, Cluster, arenaedm::MapTag::sparse_ambig> clusters;
    arenaedm::Map<std::size_t, Score, arenaedm::MapTag::ordered> scores;
    explicit Event(arenaedm::LocalMemory & lmem)
        : run(0), hits(lmem), clusters(lmem), scores(lmem) {}
};

}  // namespace toy

#define _M_toy_Hit_fields(m) \
    m(0, id, (DetKey), "", "id") \
    m(1, energy, (double), "", "energy")

#define _M_toy_Cluster_fields(m) \
    m(0, hits, (arenaedm::Map<DetKey, toy::Hit, arenaedm::MapTag::sparse_ambig>), "", "hits")

#define _M_toy_Score_fields(m) \
    m(0, parent, (arenaedm::mem::Ref<toy::Score>), "", "parent") \
    m(1, value, (double), "", "value")

#define _M_toy_Raw_fields(m) \
    m(0, samples, (arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type), "", "samples") \
    m(1, payload, (std::variant<std::monostate, arenaedm::mem::Ref<toy::Hit>, arenaedm::mem::Ref<toy::Cluster>>), "", "payload") \
    m(2, window, (float), "[4]", "window")

#define _M_toy_Event_fields(m) \
    m(0, run, (int), "", "run") \
    m(1, truth, (arenaedm::mem::Ref<toy::Hit>), "", "truth") \
    m(2, hits, (arenaedm::Map<DetKey, toy::Hit, arenaedm::MapTag::sparse>), "", "hits") \
    m(3, clusters, (arenaedm::Map<DetKey, toy::Cluster, arenaedm::MapTag::sparse_ambig>), "", "clusters") \
    m(4, scores, (arenaedm::Map<std::size_t, toy::Score, arenaedm::MapTag::ordered>), "", "scores")

namespace arenaedm {
namespace mem {
template<> struct PoolTraits<toy::Hit> { static constexpr int id = 0; };
template<> struct PoolTraits<toy::Cluster> { static constexpr int id = 1; };
template<> struct PoolTraits<toy::Score> { static constexpr int id = 2; };
template<> struct PoolTraits<toy::Raw> { static constexpr int id = 3; };
template<> struct PoolTraits<toy::Event> { static constexpr int id = 4; };
}  // namespace mem

namespace edm {
template<> struct Traits<toy::Hit> {
    static constexpr char typeName[] = "Hit";
    template<typename CallableT, typename ObjectT = toy::Hit>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Hit_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Cluster> {
    static constexpr char typeName[] = "Cluster";
    template<typename CallableT, typename ObjectT = toy::Cluster>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Cluster_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Score> {
    static constexpr char typeName[] = "Score";
    template<typename CallableT, typename ObjectT = toy::Score>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Score_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Raw> {
    static constexpr char typeName[] = "Raw";
    template<typename CallableT, typename ObjectT = toy::Raw>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Raw_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Event> {
    static constexpr char typeName[] = "Event";
    template<typename CallableT, typename ObjectT = toy::Event>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Event_fields(_M_arenaedm_traits_visit)
    }
};
}  // namespace edm
}  // namespace arenaedm
