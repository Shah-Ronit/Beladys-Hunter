#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Refs = std::vector<int>;

class Policy {
public:
    virtual ~Policy() = default;
    virtual std::string name() const = 0;
    virtual void reset(int frames, const Refs& refs) = 0;
    virtual bool access(int page, size_t t) = 0;
    virtual Refs resident() const = 0;
};

Refs sorted(Refs r) {
    std::sort(r.begin(), r.end());
    return r;
}

bool contains(const Refs& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

class Fifo : public Policy {
public:
    std::string name() const override { return "FIFO"; }
    void reset(int frames, const Refs&) override {
        cap_ = frames;
        q_.clear();
    }
    bool access(int page, size_t) override {
        if (std::find(q_.begin(), q_.end(), page) != q_.end()) return false;
        if (static_cast<int>(q_.size()) == cap_) q_.pop_front();
        q_.push_back(page);
        return true;
    }
    Refs resident() const override { return sorted(Refs(q_.begin(), q_.end())); }

private:
    int cap_ = 0;
    std::deque<int> q_;
};

class Lru : public Policy {
public:
    std::string name() const override { return "LRU"; }
    void reset(int frames, const Refs&) override {
        cap_ = frames;
        order_.clear();
    }
    bool access(int page, size_t) override {
        auto it = std::find(order_.begin(), order_.end(), page);
        if (it != order_.end()) {
            order_.erase(it);
            order_.push_back(page);
            return false;
        }
        if (static_cast<int>(order_.size()) == cap_) order_.erase(order_.begin());
        order_.push_back(page);
        return true;
    }
    Refs resident() const override { return sorted(order_); }

private:
    int cap_ = 0;
    Refs order_;
};

class OptPolicy : public Policy {
public:
    std::string name() const override { return "OPT"; }
    void reset(int frames, const Refs& refs) override {
        cap_ = frames;
        refs_ = &refs;
        mem_.clear();
    }
    bool access(int page, size_t t) override {
        if (contains(mem_, page)) return false;
        if (static_cast<int>(mem_.size()) == cap_) {
            size_t victim = 0;
            size_t victimNext = 0;
            for (size_t i = 0; i < mem_.size(); ++i) {
                size_t next = SIZE_MAX;
                for (size_t k = t + 1; k < refs_->size(); ++k) {
                    if ((*refs_)[k] == mem_[i]) {
                        next = k;
                        break;
                    }
                }
                if (i == 0 || next > victimNext || (next == victimNext && mem_[i] < mem_[victim])) {
                    victim = i;
                    victimNext = next;
                }
            }
            mem_.erase(mem_.begin() + static_cast<long>(victim));
        }
        mem_.push_back(page);
        return true;
    }
    Refs resident() const override { return sorted(mem_); }

private:
    int cap_ = 0;
    const Refs* refs_ = nullptr;
    Refs mem_;
};

class Lfu : public Policy {
public:
    std::string name() const override { return "LFU"; }
    void reset(int frames, const Refs&) override {
        cap_ = frames;
        mem_.clear();
        count_.clear();
        last_.clear();
    }
    bool access(int page, size_t t) override {
        bool hit = contains(mem_, page);
        if (!hit) {
            if (static_cast<int>(mem_.size()) == cap_) {
                size_t victim = 0;
                for (size_t i = 1; i < mem_.size(); ++i) {
                    auto a = std::make_pair(count_[mem_[i]], last_[mem_[i]]);
                    auto b = std::make_pair(count_[mem_[victim]], last_[mem_[victim]]);
                    if (a < b) victim = i;
                }
                mem_.erase(mem_.begin() + static_cast<long>(victim));
            }
            mem_.push_back(page);
        }
        ++count_[page];
        last_[page] = t;
        return !hit;
    }
    Refs resident() const override { return sorted(mem_); }

private:
    int cap_ = 0;
    Refs mem_;
    std::map<int, long> count_;
    std::map<int, size_t> last_;
};

class LfuReset : public Policy {
public:
    std::string name() const override { return "LFU-RESET"; }
    void reset(int frames, const Refs&) override {
        cap_ = frames;
        mem_.clear();
    }
    bool access(int page, size_t t) override {
        for (auto& e : mem_) {
            if (e.page == page) {
                ++e.count;
                e.last = t;
                return false;
            }
        }
        if (static_cast<int>(mem_.size()) == cap_) {
            size_t victim = 0;
            for (size_t i = 1; i < mem_.size(); ++i) {
                if (std::make_pair(mem_[i].count, mem_[i].last) < std::make_pair(mem_[victim].count, mem_[victim].last)) victim = i;
            }
            mem_.erase(mem_.begin() + static_cast<long>(victim));
        }
        mem_.push_back(Entry{page, 1, t});
        return true;
    }
    Refs resident() const override {
        Refs r;
        for (const auto& e : mem_) r.push_back(e.page);
        return sorted(r);
    }

private:
    struct Entry {
        int page;
        long count;
        size_t last;
    };
    int cap_ = 0;
    std::vector<Entry> mem_;
};

class Clock : public Policy {
public:
    std::string name() const override { return "CLOCK"; }
    void reset(int frames, const Refs&) override {
        n_ = frames;
        hand_ = 0;
        page_.assign(static_cast<size_t>(n_), -1);
        ref_.assign(static_cast<size_t>(n_), 0);
    }
    bool access(int page, size_t) override {
        for (int i = 0; i < n_; ++i) {
            if (page_[static_cast<size_t>(i)] == page) {
                ref_[static_cast<size_t>(i)] = 1;
                return false;
            }
        }
        for (;;) {
            size_t h = static_cast<size_t>(hand_);
            if (page_[h] == -1 || ref_[h] == 0) {
                page_[h] = page;
                ref_[h] = 1;
                hand_ = (hand_ + 1) % n_;
                return true;
            }
            ref_[h] = 0;
            hand_ = (hand_ + 1) % n_;
        }
    }
    Refs resident() const override {
        Refs r;
        for (int p : page_) {
            if (p != -1) r.push_back(p);
        }
        return sorted(r);
    }

private:
    int n_ = 0;
    int hand_ = 0;
    Refs page_;
    std::vector<char> ref_;
};

struct Entry {
    std::string name;
    std::string info;
    std::function<std::unique_ptr<Policy>()> make;
};

const std::vector<Entry>& registry() {
    static const std::vector<Entry> r = {
        {"FIFO", "evict the page that was loaded first", [] { return std::make_unique<Fifo>(); }},
        {"CLOCK", "second chance: skip pages whose reference bit is set", [] { return std::make_unique<Clock>(); }},
        {"LRU", "evict the least recently used page", [] { return std::make_unique<Lru>(); }},
        {"OPT", "evict the page used furthest in the future", [] { return std::make_unique<OptPolicy>(); }},
        {"LFU", "evict the least frequently used page, counts kept after eviction", [] { return std::make_unique<Lfu>(); }},
        {"LFU-RESET", "like LFU but a page's count restarts when it is reloaded", [] { return std::make_unique<LfuReset>(); }},
    };
    return r;
}

int simulate(Policy& p, const Refs& refs, int frames, std::vector<Refs>* states) {
    p.reset(frames, refs);
    int faults = 0;
    if (states) {
        states->clear();
        states->reserve(refs.size());
    }
    for (size_t t = 0; t < refs.size(); ++t) {
        if (p.access(refs[t], t)) ++faults;
        if (states) states->push_back(p.resident());
    }
    return faults;
}

struct Fit {
    int best;
    long score;
};

struct Anomaly {
    Refs refs;
    int from = 0;
    int to = 0;
    int faultsFrom = 0;
    int faultsTo = 0;
    std::vector<int> curve;
};

class Evaluator {
public:
    Evaluator(Policy& p, int maxF) : p_(p), maxF_(maxF) {}

    std::vector<int> curve(const Refs& refs) {
        ++evals;
        std::vector<int> c(static_cast<size_t>(maxF_) + 1, 0);
        for (int f = 1; f <= maxF_; ++f) c[static_cast<size_t>(f)] = simulate(p_, refs, f, nullptr);
        return c;
    }

    Fit fit(const Refs& refs) {
        std::vector<int> c = curve(refs);
        int best = -1000000;
        long nondec = 0;
        for (int f = 1; f < maxF_; ++f) {
            int d = c[static_cast<size_t>(f) + 1] - c[static_cast<size_t>(f)];
            best = std::max(best, d);
            if (d >= 0) ++nondec;
        }
        return Fit{best, static_cast<long>(best) * 8 + nondec};
    }

    bool anomalous(const Refs& refs) {
        std::vector<int> c = curve(refs);
        for (int f = 1; f < maxF_; ++f) {
            if (c[static_cast<size_t>(f) + 1] > c[static_cast<size_t>(f)]) return true;
        }
        return false;
    }

    Anomaly describe(const Refs& refs) {
        Anomaly a;
        a.refs = refs;
        a.curve = curve(refs);
        int best = 0;
        for (int f = 1; f < maxF_; ++f) {
            int d = a.curve[static_cast<size_t>(f) + 1] - a.curve[static_cast<size_t>(f)];
            if (d > best) {
                best = d;
                a.from = f;
                a.to = f + 1;
                a.faultsFrom = a.curve[static_cast<size_t>(f)];
                a.faultsTo = a.curve[static_cast<size_t>(f) + 1];
            }
        }
        return a;
    }

    uint64_t evals = 0;

private:
    Policy& p_;
    int maxF_;
};

struct Violation {
    size_t step = 0;
    int page = 0;
    int smaller = 0;
    Refs smallSet;
    Refs largeSet;
    Refs missing;
};

std::optional<Violation> inclusion(Policy& p, const Refs& refs, int maxF) {
    std::vector<std::vector<Refs>> st(static_cast<size_t>(maxF) + 1);
    for (int f = 1; f <= maxF; ++f) simulate(p, refs, f, &st[static_cast<size_t>(f)]);
    for (size_t t = 0; t < refs.size(); ++t) {
        for (int f = 1; f < maxF; ++f) {
            const Refs& a = st[static_cast<size_t>(f)][t];
            const Refs& b = st[static_cast<size_t>(f) + 1][t];
            if (!std::includes(b.begin(), b.end(), a.begin(), a.end())) {
                Violation v;
                v.step = t + 1;
                v.page = refs[t];
                v.smaller = f;
                v.smallSet = a;
                v.largeSet = b;
                std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(v.missing));
                return v;
            }
        }
    }
    return std::nullopt;
}

std::string joinRefs(const Refs& r) {
    std::string s;
    for (size_t i = 0; i < r.size(); ++i) {
        if (i) s += ' ';
        s += std::to_string(r[i]);
    }
    return s;
}

std::string setStr(const Refs& v) {
    std::string s = "{";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ',';
        s += std::to_string(v[i]);
    }
    return s + "}";
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    return s;
}

bool parseRefs(const std::string& text, Refs& out) {
    out.clear();
    std::string t = text;
    for (char& c : t) {
        if (c == ',') c = ' ';
    }
    std::istringstream in(t);
    std::string tok;
    while (in >> tok) {
        char* end = nullptr;
        long v = strtol(tok.c_str(), &end, 10);
        if (*end != '\0' || v < 0 || v > 100000) return false;
        out.push_back(static_cast<int>(v));
    }
    return !out.empty();
}

Refs canonical(const Refs& r) {
    std::map<int, int> label;
    Refs out;
    for (int x : r) {
        auto it = label.find(x);
        if (it == label.end()) it = label.emplace(x, static_cast<int>(label.size()) + 1).first;
        out.push_back(it->second);
    }
    return out;
}

Refs shrink(const Refs& start, const std::function<bool(const Refs&)>& keep) {
    Refs cur = start;
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < cur.size();) {
            Refs cand = cur;
            cand.erase(cand.begin() + static_cast<long>(i));
            if (!cand.empty() && keep(cand)) {
                cur = cand;
                changed = true;
            } else {
                ++i;
            }
        }
    }
    Refs relabeled = canonical(cur);
    if (keep(relabeled)) return relabeled;
    return cur;
}

struct Settings {
    std::string method = "hill";
    int frames = 5;
    int pages = 7;
    int len = 20;
    int trials = 30;
    long iters = 3000;
    uint64_t seed = 12345;
    int budgetSec = 30;
    int runs = 5000;
    int checkLen = 40;
    int checkPages = 8;
};

Refs randomRefs(std::mt19937_64& rng, int len, int pages) {
    Refs r(static_cast<size_t>(len));
    for (int& x : r) x = 1 + static_cast<int>(rng() % static_cast<uint64_t>(pages));
    return r;
}

Refs mutate(Refs r, std::mt19937_64& rng, int pages) {
    size_t n = r.size();
    auto pos = [&]() { return static_cast<size_t>(rng() % n); };
    switch (rng() % 4) {
        case 0:
            r[pos()] = 1 + static_cast<int>(rng() % static_cast<uint64_t>(pages));
            break;
        case 1:
            std::swap(r[pos()], r[pos()]);
            break;
        case 2: {
            size_t a = pos();
            size_t b = pos();
            r[a] = r[b];
            break;
        }
        default: {
            size_t a = pos();
            size_t b = pos();
            if (a > b) std::swap(a, b);
            std::rotate(r.begin() + static_cast<long>(a), r.begin() + static_cast<long>(a) + (b > a ? 1 : 0), r.begin() + static_cast<long>(b) + 1);
            break;
        }
    }
    return r;
}

std::optional<Refs> searchRandom(Evaluator& ev, std::mt19937_64& rng, const Settings& s) {
    for (long i = 0; i < s.iters; ++i) {
        Refs r = randomRefs(rng, s.len, s.pages);
        if (ev.anomalous(r)) return r;
    }
    return std::nullopt;
}

std::optional<Refs> searchHill(Evaluator& ev, std::mt19937_64& rng, const Settings& s) {
    Refs cur = randomRefs(rng, s.len, s.pages);
    Fit curFit = ev.fit(cur);
    for (long i = 0; i < s.iters; ++i) {
        if (curFit.best > 0) return cur;
        Refs cand = mutate(cur, rng, s.pages);
        Fit f = ev.fit(cand);
        if (f.score >= curFit.score) {
            cur = cand;
            curFit = f;
        }
    }
    if (curFit.best > 0) return cur;
    return std::nullopt;
}

std::optional<Refs> searchGenetic(Evaluator& ev, std::mt19937_64& rng, const Settings& s) {
    const size_t popSize = 40;
    std::vector<Refs> pop;
    for (size_t i = 0; i < popSize; ++i) pop.push_back(randomRefs(rng, s.len, s.pages));
    long budget = s.iters;
    std::vector<Fit> fits(popSize);
    for (;;) {
        for (size_t i = 0; i < popSize; ++i) {
            fits[i] = ev.fit(pop[i]);
            if (fits[i].best > 0) return pop[i];
        }
        budget -= static_cast<long>(popSize);
        if (budget <= 0) break;
        std::vector<size_t> idx(popSize);
        for (size_t i = 0; i < popSize; ++i) idx[i] = i;
        std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return fits[a].score > fits[b].score; });
        std::vector<Refs> next;
        next.push_back(pop[idx[0]]);
        next.push_back(pop[idx[1]]);
        auto pick = [&]() -> const Refs& {
            size_t best = static_cast<size_t>(rng() % popSize);
            for (int k = 0; k < 2; ++k) {
                size_t c = static_cast<size_t>(rng() % popSize);
                if (fits[c].score > fits[best].score) best = c;
            }
            return pop[best];
        };
        while (next.size() < popSize) {
            const Refs& a = pick();
            const Refs& b = pick();
            size_t cut = static_cast<size_t>(rng() % a.size());
            Refs child(a.begin(), a.begin() + static_cast<long>(cut));
            child.insert(child.end(), b.begin() + static_cast<long>(cut), b.end());
            if (rng() % 10 < 7) child = mutate(child, rng, s.pages);
            if (rng() % 10 < 3) child = mutate(child, rng, s.pages);
            next.push_back(child);
        }
        pop = next;
    }
    return std::nullopt;
}

struct ExResult {
    bool found = false;
    Refs refs;
    uint64_t tested = 0;
    int lengthDone = 0;
    bool timedOut = false;
};

ExResult exhaustive(Evaluator& ev, int maxLen, int pages, int budgetSec) {
    ExResult res;
    auto start = std::chrono::steady_clock::now();
    for (int L = 2; L <= maxLen && !res.found && !res.timedOut; ++L) {
        Refs s(static_cast<size_t>(L));
        std::function<void(int, int)> rec = [&](int pos, int used) {
            if (res.found || res.timedOut) return;
            if (pos == L) {
                ++res.tested;
                if ((res.tested & 4095) == 0) {
                    double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    if (el > budgetSec) {
                        res.timedOut = true;
                        return;
                    }
                }
                if (ev.anomalous(s)) {
                    res.found = true;
                    res.refs = s;
                }
                return;
            }
            int top = std::min(used + 1, pages);
            for (int v = 1; v <= top; ++v) {
                s[static_cast<size_t>(pos)] = v;
                rec(pos + 1, std::max(used, v));
                if (res.found || res.timedOut) return;
            }
        };
        rec(0, 0);
        if (!res.found && !res.timedOut) res.lengthDone = L;
    }
    return res;
}

struct HuntResult {
    bool found = false;
    Anomaly an;
    uint64_t evals = 0;
    double ms = 0;
    bool exhaustiveRun = false;
    int provenUpTo = 0;
    bool timedOut = false;
    uint64_t tested = 0;
};

HuntResult hunt(const Entry& e, const Settings& s, std::mt19937_64& rng) {
    HuntResult res;
    std::unique_ptr<Policy> p = e.make();
    Evaluator ev(*p, s.frames);
    auto start = std::chrono::steady_clock::now();
    if (s.method == "exhaustive") {
        res.exhaustiveRun = true;
        ExResult ex = exhaustive(ev, s.len, s.pages, s.budgetSec);
        res.provenUpTo = ex.lengthDone;
        res.timedOut = ex.timedOut;
        res.tested = ex.tested;
        if (ex.found) {
            res.found = true;
            res.an = ev.describe(ex.refs);
        }
    } else {
        for (int t = 0; t < s.trials; ++t) {
            std::optional<Refs> raw;
            if (s.method == "random") {
                raw = searchRandom(ev, rng, s);
            } else if (s.method == "genetic") {
                raw = searchGenetic(ev, rng, s);
            } else {
                raw = searchHill(ev, rng, s);
            }
            if (!raw) continue;
            Refs m = shrink(*raw, [&](const Refs& r) { return ev.anomalous(r); });
            Anomaly a = ev.describe(m);
            if (!res.found || m.size() < res.an.refs.size()) {
                res.an = a;
                res.found = true;
            }
        }
    }
    res.evals = ev.evals;
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return res;
}

struct IncResult {
    bool violated = false;
    uint64_t tested = 0;
    Refs refs;
    Violation v;
};

IncResult randomInclusion(const Entry& e, const Settings& s, std::mt19937_64& rng) {
    IncResult res;
    std::unique_ptr<Policy> p = e.make();
    for (int i = 0; i < s.runs; ++i) {
        Refs r = randomRefs(rng, s.checkLen, s.checkPages);
        ++res.tested;
        if (inclusion(*p, r, s.frames)) {
            Refs m = shrink(r, [&](const Refs& x) { return inclusion(*p, x, s.frames).has_value(); });
            res.violated = true;
            res.refs = m;
            res.v = *inclusion(*p, m, s.frames);
            return res;
        }
    }
    return res;
}

void printCurve(const std::vector<int>& c, int markTo) {
    int maxF = static_cast<int>(c.size()) - 1;
    std::printf("      frames:");
    for (int f = 1; f <= maxF; ++f) std::printf("%5d", f);
    std::printf("\n      faults:");
    for (int f = 1; f <= maxF; ++f) std::printf("%5d", c[static_cast<size_t>(f)]);
    std::printf("\n");
    if (markTo > 0) {
        std::printf("             ");
        for (int f = 1; f <= maxF; ++f) std::printf("%5s", f == markTo ? "^" : "");
        std::printf("   more frames, more faults\n");
    }
}

void printViolation(const Violation& v) {
    std::printf("      step %zu (page %d referenced): %d frames hold %s, %d frames hold %s\n", v.step, v.page, v.smaller,
                setStr(v.smallSet).c_str(), v.smaller + 1, setStr(v.largeSet).c_str());
    std::printf("      only in the smaller set: %s\n", setStr(v.missing).c_str());
}

struct Args {
    std::string cmd;
    std::map<std::string, std::string> opt;
    bool has(const std::string& k) const { return opt.count(k) > 0; }
    std::string str(const std::string& k, const std::string& d) const {
        auto it = opt.find(k);
        return it == opt.end() ? d : it->second;
    }
    long num(const std::string& k, long d) const {
        auto it = opt.find(k);
        if (it == opt.end()) return d;
        return strtol(it->second.c_str(), nullptr, 10);
    }
};

Args parseArgs(int argc, char** argv) {
    Args a;
    if (argc > 1) a.cmd = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string k = argv[i];
        if (k.rfind("--", 0) != 0) continue;
        k = k.substr(2);
        if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) {
            a.opt[k] = argv[++i];
        } else {
            a.opt[k] = "1";
        }
    }
    return a;
}

std::vector<const Entry*> selectPolicies(const Args& a) {
    std::string want = upper(a.str("policy", "all"));
    std::vector<const Entry*> out;
    if (want == "ALL") {
        for (const Entry& e : registry()) out.push_back(&e);
        return out;
    }
    std::istringstream in(want);
    std::string tok;
    while (std::getline(in, tok, ',')) {
        bool ok = false;
        for (const Entry& e : registry()) {
            if (e.name == tok) {
                out.push_back(&e);
                ok = true;
            }
        }
        if (!ok) std::fprintf(stderr, "unknown policy: %s (try the list command)\n", tok.c_str());
    }
    return out;
}

Settings readSettings(const Args& a) {
    Settings s;
    s.method = a.str("method", "hill");
    s.frames = static_cast<int>(a.num("frames", 5));
    s.pages = static_cast<int>(a.num("pages", 7));
    s.len = static_cast<int>(a.num("len", s.method == "exhaustive" ? 12 : 20));
    s.trials = static_cast<int>(a.num("trials", 30));
    s.iters = a.num("iters", 3000);
    s.seed = static_cast<uint64_t>(a.num("seed", 12345));
    s.budgetSec = static_cast<int>(a.num("budget", 30));
    s.runs = static_cast<int>(a.num("runs", 5000));
    s.checkLen = static_cast<int>(a.num("check-len", 40));
    s.checkPages = static_cast<int>(a.num("check-pages", 8));
    if (s.frames < 2) s.frames = 2;
    if (s.pages < 2) s.pages = 2;
    if (s.len < 3) s.len = 3;
    if (s.checkLen < 3) s.checkLen = 3;
    if (s.checkPages < 2) s.checkPages = 2;
    return s;
}

bool validMethod(const std::string& m) { return m == "hill" || m == "random" || m == "genetic" || m == "exhaustive"; }

void usage() {
    std::printf(
        "belady - Belady anomaly hunter and inclusion-property checker\n\n"
        "commands\n"
        "  list                          show the built-in policies\n"
        "  sim    [--refs \"1 2 3\"] [--policy P] [--frames N] [--trace]\n"
        "                                fault counts for 1..N frames (default string is the classic anomaly)\n"
        "  check  [--refs \"1 2 3\"] [--policy P] [--frames N]\n"
        "         [--runs R] [--check-len L] [--check-pages K] [--seed S]\n"
        "                                inclusion-property check; with --refs on that string, otherwise on\n"
        "                                R random strings, reporting and shrinking the first violation\n"
        "  hunt   [--policy P] [--method hill|random|genetic|exhaustive] [--frames N] [--pages K]\n"
        "         [--len L] [--trials T] [--iters I] [--budget SEC] [--seed S]\n"
        "                                search for the shortest string where more frames give more faults\n"
        "  suite  same options as hunt   hunt plus a random inclusion check for every policy, with a summary\n\n"
        "policies: FIFO CLOCK LRU OPT LFU LFU-RESET (comma-separated list or all)\n"
        "to add a policy, derive a class from Policy and add one line to registry()\n");
}

int cmdList() {
    for (const Entry& e : registry()) std::printf("%-10s %s\n", e.name.c_str(), e.info.c_str());
    return 0;
}

int cmdSim(const Args& a) {
    Refs refs;
    std::string text = a.str("refs", "1 2 3 4 1 2 5 1 2 3 4 5");
    if (!parseRefs(text, refs)) {
        std::fprintf(stderr, "could not read --refs\n");
        return 1;
    }
    Settings s = readSettings(a);
    std::printf("reference string (%zu): %s\n\n", refs.size(), joinRefs(refs).c_str());
    for (const Entry* e : selectPolicies(a)) {
        std::unique_ptr<Policy> p = e->make();
        if (a.has("trace")) {
            int f = static_cast<int>(a.num("frames", 3));
            std::vector<Refs> states;
            int faults = simulate(*p, refs, f, &states);
            std::printf("%s with %d frames\n", e->name.c_str(), f);
            std::printf("  step  page  result  resident\n");
            Refs prev;
            for (size_t t = 0; t < refs.size(); ++t) {
                std::printf("  %4zu  %4d  %-6s  %s\n", t + 1, refs[t], contains(prev, refs[t]) ? "hit" : "FAULT", setStr(states[t]).c_str());
                prev = states[t];
            }
            std::printf("  total faults: %d\n\n", faults);
            continue;
        }
        Evaluator ev(*p, s.frames);
        Anomaly an = ev.describe(refs);
        std::printf("%s\n", e->name.c_str());
        printCurve(an.curve, an.to);
        if (an.to > 0) {
            std::printf("      BELADY ANOMALY: %d -> %d frames, %d -> %d faults\n\n", an.from, an.to, an.faultsFrom, an.faultsTo);
        } else {
            std::printf("      faults never increase with more frames\n\n");
        }
    }
    return 0;
}

int cmdCheck(const Args& a) {
    Settings s = readSettings(a);
    std::mt19937_64 rng(s.seed);
    bool onString = a.has("refs");
    Refs refs;
    if (onString && !parseRefs(a.str("refs", ""), refs)) {
        std::fprintf(stderr, "could not read --refs\n");
        return 1;
    }
    if (onString) {
        std::printf("inclusion check on: %s  (frames 1..%d)\n\n", joinRefs(refs).c_str(), s.frames);
    } else {
        std::printf("inclusion check on %d random strings (length %d, %d pages, frames 1..%d, seed %llu)\n\n", s.runs, s.checkLen,
                    s.checkPages, s.frames, static_cast<unsigned long long>(s.seed));
    }
    for (const Entry* e : selectPolicies(a)) {
        std::unique_ptr<Policy> p = e->make();
        if (onString) {
            std::optional<Violation> v = inclusion(*p, refs, s.frames);
            if (!v) {
                std::printf("%-10s inclusion HOLDS on this string\n", e->name.c_str());
            } else {
                std::printf("%-10s inclusion VIOLATED\n", e->name.c_str());
                printViolation(*v);
            }
        } else {
            IncResult r = randomInclusion(*e, s, rng);
            if (!r.violated) {
                std::printf("%-10s inclusion HELD on all %llu strings\n", e->name.c_str(), static_cast<unsigned long long>(r.tested));
            } else {
                std::printf("%-10s inclusion VIOLATED (first violation after %llu strings)\n", e->name.c_str(),
                            static_cast<unsigned long long>(r.tested));
                std::printf("      shrunk to %zu references: %s\n", r.refs.size(), joinRefs(r.refs).c_str());
                printViolation(r.v);
            }
        }
    }
    return 0;
}

void printHuntDetail(const Entry& e, const HuntResult& r, const Settings& s) {
    if (!r.found) {
        if (r.exhaustiveRun) {
            std::printf("%-10s NO anomaly in %llu strings%s\n", e.name.c_str(), static_cast<unsigned long long>(r.tested),
                        r.timedOut ? " (stopped by time budget)" : "");
            std::printf("      checked every string up to length %d over at most %d pages, frames 1..%d\n", r.provenUpTo, s.pages, s.frames);
        } else {
            std::printf("%-10s NO anomaly found in %llu evaluations (%s search)\n", e.name.c_str(), static_cast<unsigned long long>(r.evals),
                        s.method.c_str());
        }
        std::printf("      time %.0f ms\n", r.ms);
        return;
    }
    std::printf("%-10s ANOMALY FOUND, shortest string has %zu references%s\n", e.name.c_str(), r.an.refs.size(),
                r.exhaustiveRun ? " (provably shortest within the search bounds)" : "");
    std::printf("      refs: %s\n", joinRefs(r.an.refs).c_str());
    printCurve(r.an.curve, r.an.to);
    std::printf("      %d -> %d frames raises faults %d -> %d\n", r.an.from, r.an.to, r.an.faultsFrom, r.an.faultsTo);
    std::unique_ptr<Policy> p = e.make();
    std::optional<Violation> v = inclusion(*p, r.an.refs, s.frames);
    if (v) {
        std::printf("      inclusion property broken on this string:\n");
        printViolation(*v);
    }
    std::printf("      time %.0f ms, %llu evaluations\n", r.ms, static_cast<unsigned long long>(r.evals));
}

int cmdHunt(const Args& a, bool withSuite) {
    Settings s = readSettings(a);
    if (!validMethod(s.method)) {
        std::fprintf(stderr, "unknown method: %s\n", s.method.c_str());
        return 1;
    }
    std::mt19937_64 rng(s.seed);
    std::printf("method %s, frames 1..%d, up to %d pages, string length %d, seed %llu\n\n", s.method.c_str(), s.frames, s.pages, s.len,
                static_cast<unsigned long long>(s.seed));
    struct Row {
        std::string name;
        HuntResult h;
        IncResult inc;
    };
    std::vector<Row> rows;
    for (const Entry* e : selectPolicies(a)) {
        Row row;
        row.name = e->name;
        row.h = hunt(*e, s, rng);
        printHuntDetail(*e, row.h, s);
        if (withSuite) {
            row.inc = randomInclusion(*e, s, rng);
            if (row.inc.violated) {
                std::printf("      random inclusion check: VIOLATED after %llu strings, shrunk to: %s\n",
                            static_cast<unsigned long long>(row.inc.tested), joinRefs(row.inc.refs).c_str());
            } else {
                std::printf("      random inclusion check: held on all %llu strings\n", static_cast<unsigned long long>(row.inc.tested));
            }
        }
        std::printf("\n");
        rows.push_back(row);
    }
    if (withSuite) {
        std::printf("summary\n");
        std::printf("  %-10s %-14s %-8s %-14s %s\n", "policy", "anomaly", "length", "faults", "inclusion property");
        for (const Row& r : rows) {
            std::string len = r.h.found ? std::to_string(r.h.an.refs.size()) : "-";
            std::string faults = r.h.found ? std::to_string(r.h.an.faultsFrom) + " -> " + std::to_string(r.h.an.faultsTo) : "-";
            std::string frames = r.h.found ? std::to_string(r.h.an.from) + "->" + std::to_string(r.h.an.to) + " frames" : "none found";
            std::printf("  %-10s %-14s %-8s %-14s %s\n", r.name.c_str(), frames.c_str(), len.c_str(), faults.c_str(),
                        r.inc.violated ? "VIOLATED (not a stack algorithm)" : "held (consistent with a stack algorithm)");
        }
    }
    return 0;
}

}

int main(int argc, char** argv) {
    Args a = parseArgs(argc, argv);
    if (a.cmd == "list") return cmdList();
    if (a.cmd == "sim") return cmdSim(a);
    if (a.cmd == "check") return cmdCheck(a);
    if (a.cmd == "hunt") return cmdHunt(a, false);
    if (a.cmd == "suite") return cmdHunt(a, true);
    usage();
    return a.cmd.empty() || a.cmd == "help" ? 0 : 1;
}
