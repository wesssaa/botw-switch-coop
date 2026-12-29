// Vloeiende beweging van de partner (interp.hpp) : nagespeelde lijn met de cijfers van de speelsessie van 28-12-2026 (20 tot 30
// beelden/s, netwerkdraden die om de 15 ms kijken, af en toe 130 ms stil). Oude weg (moment van aankomst) naast PT (tijd van de pose).
#include "../plugin/overlay/source/program/interp.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <vector>

using namespace coop::interp;

namespace {
    int s_Wrong = 0;
    void Check(bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "OK" : "FOUT", what);
        s_Wrong += !ok;
    }

    struct Result { double m_Wobble, m_Still; float m_Delay; };

    /* Partner loopt 5 m/s rechtdoor ; hoe gelijkmatig ziet onze speler dat ? stamped : met PT. */
    Result Run(bool stamped, double senderFrame, unsigned seed, bool oldDelayOnly) {
        (void)oldDelayOnly;
        std::mt19937 r(seed);
        const auto rnd = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(r); };
        /* Zender : beelden, en een netwerkdraad die de laatste stand stuurt. */
        struct Msg { double m_Arrive, m_X; std::uint32_t m_At; };
        std::vector<Msg> msgs;
        double frame = 0.0, x = 0.0, lastArrive = 0.0, stall = 0.0;
        std::uint32_t at = 0, sentAt = ~0u;
        for (double t = 0.0; t < 120000.0;) {
            t += rnd(14.0, 24.0);
            while (frame < t) {
                x = frame * 0.005;
                at = static_cast<std::uint32_t>(frame) + 777000u;
                frame += senderFrame * rnd(0.85, 1.15) + (rnd(0.0, 1.0) < 0.005 ? 100.0 : 0.0);
            }
            if (at == sentAt)
                continue;
            sentAt = at;
            const double arrive = std::max(lastArrive, t + rnd(12.0, 22.0) + (rnd(0.0, 1.0) < 0.01 ? 60.0 : 0.0));
            lastArrive = arrive;
            msgs.push_back({ arrive, x, at });
        }
        Pace pace;
        Stamp stamp;
        std::deque<Point> ring;
        float delay = 100.0f;
        double poll = 0.0, sum = 0.0, sq = 0.0, prevX = 0.0, prevT = 0.0;
        int n = 0, still = 0;
        std::size_t next = 0;
        for (double t = 0.0; t < 119000.0;) {
            const double gap = 50.0 * rnd(0.97, 1.03);
            t += gap;
            while (poll < t) {
                poll += rnd(14.0, 18.0) + (rnd(0.0, 1.0) < 0.0015 ? 120.0 : 0.0);
                if (poll > t)
                    break;
                for (; next < msgs.size() && msgs[next].m_Arrive <= poll; next++) {
                    const auto now = static_cast<std::uint64_t>(poll);
                    Point p;
                    p.m_Pos[0] = static_cast<float>(msgs[next].m_X);
                    p.m_TimeMs = now;
                    float late = 0.0f;
                    if (stamped && !stamp.Map(msgs[next].m_At, now, p.m_TimeMs, late))
                        continue;
                    if (!ring.empty())
                        Feed(pace, Distance(ring.back().m_Pos, p.m_Pos), p.m_TimeMs - ring.back().m_TimeMs);
                    if (stamped)
                        FeedLate(pace, late);
                    ring.push_back(p);
                    if (ring.size() > 8)
                        ring.pop_front();
                }
            }
            if (ring.size() < 3)
                continue;
            delay = StepDelay(delay, TargetDelay(pace));
            const auto render = static_cast<std::uint64_t>(t - delay);
            float out[3];
            if (render >= ring.back().m_TimeMs) {
                Ahead(ring[ring.size() - 3], ring[ring.size() - 2], ring.back(), render, pace.m_IntervalMs, out,
                    stamped ? MaxStampedPaceForAheadMs : MaxPaceForAheadMs);
            } else {
                std::size_t i = ring.size() - 2;
                while (i > 0 && ring[i].m_TimeMs > render)
                    i--;
                const float k = render <= ring[i].m_TimeMs ? 0.0f
                    : static_cast<float>(render - ring[i].m_TimeMs) / static_cast<float>(ring[i + 1].m_TimeMs - ring[i].m_TimeMs);
                out[0] = ring[i].m_Pos[0] + (ring[i + 1].m_Pos[0] - ring[i].m_Pos[0]) * k;
            }
            if (t > 20000.0) {
                const double v = (out[0] - prevX) / (t - prevT) * 1000.0;
                sum += v;
                sq += v * v;
                n++;
                still += v < 1.0;
            }
            prevX = out[0];
            prevT = t;
        }
        const double mean = sum / n;
        return { std::sqrt(sq / n - mean * mean) / mean * 100.0, 100.0 * still / n, delay };
    }
}

/* Twee spellen met een vaste stap per beeld, terwijl onze code elk beeld op een ander moment draait (SteadyClock).
   sclk : partner stempelt met de gelijkmatige klok, rclk : wij tonen ermee. */
namespace steady {
struct Opt { bool sclk, rclk, fblend; double sf, rf, jit, hitch; float speed; };
struct Res { double wob, bad, lag, maxj; };
Res Run(Opt o, unsigned seed){
  std::mt19937 r(seed); auto rnd=[&](double a,double b){return std::uniform_real_distribution<double>(a,b)(r);};
  struct Msg{double arr,x;std::uint32_t at;}; std::vector<Msg> m; SteadyClock sc; double scr=1000,x=0,net=0,last=0,haveX=0; std::uint32_t at=0,sent=~0u; double cb=1000;
  std::vector<std::pair<double,double>> truth;
  while(scr<120000){ // een beeld
    double nextcb=cb; 
    double st=sc.Step(cb); std::uint32_t a2=(std::uint32_t)(o.sclk?st:cb);
    haveX=x; at=a2; truth.push_back({scr,x});
    double hold=o.sf*((rnd(0,1)<o.hitch)?4:1); scr+=hold; x+=o.sf/1000*o.speed; cb=scr+rnd(-o.jit,o.jit);
    while(net<cb){ net+=rnd(9,16); if(net>=nextcb && net<cb && at!=sent && net-0>0){ sent=at; double arr=std::max(last,net+rnd(10,20)+(rnd(0,1)<0.01?60:0)); last=arr; m.push_back({arr,haveX,at}); } }
  }
  Pace p; Stamp s; std::deque<Point> q; float delay=100; SteadyClock rc; Blend bl; bool wasAhead=false,wasHeld=false; size_t nx=0; double poll=0; scr=1000; double prev=0,pv=0; std::vector<double> v; double lag=0; int n=0; double maxj=0; size_t ti=0; unsigned long upd=0,lu=0; float lastOut=0;
  while(scr<118000){ double cbt=scr+rnd(-o.jit,o.jit); double hold=o.rf*((rnd(0,1)<o.hitch)?4:1);
    while(poll<cbt){ poll+=rnd(9,16); if(poll>cbt)break; for(;nx<m.size()&&m[nx].arr<=poll;nx++){ std::uint64_t now=poll; Point pt; pt.m_Pos[0]=m[nx].x; pt.m_TimeMs=now; float late=0; if(!s.Map(m[nx].at,now,pt.m_TimeMs,late))continue; if(!q.empty())Feed(p,Distance(q.back().m_Pos,pt.m_Pos),pt.m_TimeMs-q.back().m_TimeMs); FeedLate(p,late); q.push_back(pt); upd++; if(q.size()>(size_t)8)q.pop_front(); } }
    double now=o.rclk?rc.Step(cbt):cbt; if(!o.rclk) now=(double)(std::uint64_t)now;
    if(q.size()>=3){ delay=StepDelay(delay,TargetDelay(p)); double rd=now-(o.rclk?delay:(double)(std::uint64_t)delay); float out[3]={0,0,0}; bool ah=false,held=false; int N=q.size();
      auto ahead=[&](int k,double t,float*o2){ return k>=3&&Ahead(q[k-3],q[k-2],q[k-1],t,p.m_IntervalMs,o2,MaxStampedPaceForAheadMs);};
      if(rd>=q.back().m_TimeMs){ ah=ahead(N,rd,out); held=!ah; if(!ah) out[0]=q.back().m_Pos[0]; }
      else { int i=N-2; while(i>0&&q[i].m_TimeMs>rd)i--; double k=rd<=q[i].m_TimeMs?0:(rd-q[i].m_TimeMs)/(double)(q[i+1].m_TimeMs-q[i].m_TimeMs); out[0]=q[i].m_Pos[0]+(q[i+1].m_Pos[0]-q[i].m_Pos[0])*k; }
      if(upd!=lu){ int f=upd-lu; float sh[3]={0,0,0}; if(wasAhead){ if(f<N&&ahead(N-f,rd,sh)) bl.Start(sh,out); } else if(o.fblend&&wasHeld){ sh[0]=lastOut; bl.Start(sh,out);} }
      bl.Apply(out); wasAhead=ah; wasHeld=held; lu=upd; lastOut=out[0];
      if(scr>20000){ double vis=(out[0]-prev)/(pv/1000.0)/o.speed; v.push_back(vis); while(ti+1<truth.size()&&truth[ti+1].first<=scr)ti++; lag+=(truth[ti].second-out[0])/o.speed*1000; n++; if(vis>maxj)maxj=vis; }
      prev=out[0]; }
    pv=o.rf; scr+=hold; }
  double a=0,b=0; int bad=0; for(double y:v){a+=y;b+=y*y;bad+=y<0.6||y>1.5;} a/=v.size(); return {std::sqrt(b/v.size()-a*a)/a*100,100.0*bad/v.size(),lag/n,maxj};
}
}

int main() {
    struct Pair { const char* m_Name; double m_Sender, m_Ours, m_Jitter, m_Hitch; };
    for (const Pair& p : { Pair { "30 en 30", 33.33, 33.33, 9, 0.003 }, Pair { "20 en 20", 50, 50, 12, 0.005 }, Pair { "30 en 20", 33.33, 50, 10, 0.003 },
                           Pair { "20 en 30", 50, 33.33, 10, 0.003 } }) {
        steady::Res was {}, is {};
        for (unsigned seed = 1; seed <= 4; seed++) {
            const auto a = steady::Run({ false, false, false, p.m_Sender, p.m_Ours, p.m_Jitter, p.m_Hitch, 5 }, seed);
            const auto b = steady::Run({ true, true, false, p.m_Sender, p.m_Ours, p.m_Jitter, p.m_Hitch, 5 }, seed);
            was.wob += a.wob / 4, is.wob += b.wob / 4, was.bad += a.bad / 4, is.bad += b.bad / 4, is.lag += b.lag / 4;
        }
        std::printf("%s beelden/s : schommeling %.1f%% -> %.1f%%, schokkerige beelden %.1f%% -> %.1f%%, achter %.0f ms\n", p.m_Name, was.wob, is.wob, was.bad, is.bad, is.lag);
        Check(is.wob < 18.0 && is.bad < 3.0, "gelijkmatige klok : vloeiend");
        Check(is.lag < 160.0, "bijna tegelijk");
    }
    for (const double frame : { 33.0, 50.0 }) {
        double was = 0.0, is = 0.0, wasStill = 0.0, isStill = 0.0;
        for (unsigned seed = 1; seed <= 8; seed++) {
            const Result a = Run(false, frame, seed, false), b = Run(true, frame, seed, false);
            was += a.m_Wobble / 8, is += b.m_Wobble / 8, wasStill += a.m_Still / 8, isStill += b.m_Still / 8;
            if (seed == 1)
                std::printf("vertraging : oud %.0f ms, met PT %.0f ms\n", static_cast<double>(a.m_Delay), static_cast<double>(b.m_Delay));
        }
        std::printf("partner op %.0f beelden/s : snelheid schommelt %.1f%% -> %.1f%%, stilstaande beelden %.2f%% -> %.2f%%\n", 1000.0 / frame,
            was, is, wasStill, isStill);
        Check(is < was * 0.6, "met PT veel gelijkmatiger");
        Check(isStill <= wasStill, "niet vaker stil");
    }

    Stamp s;
    std::uint64_t shown = 0, last = 0;
    float late = 0.0f;
    Check(s.Map(0xffffffe0u, 5000, shown, late) && shown == 5000, "eerste pose : nu");
    Check(s.Map(0x00000010u, 5048, shown, late) && shown > 5000 && shown <= 5048, "klok van de partner loopt over");
    Check(!s.Map(0x00000010u, 5100, shown, late), "zelfde beeld nog eens telt niet");
    last = shown;
    bool steady = true;
    std::mt19937 r(3);
    for (std::uint32_t i = 1; i < 2000; i++) {
        const std::uint64_t now = 5048 + i * 33 + r() % 40;
        steady = steady && s.Map(0x10u + i * 33, now, shown, late) && shown > last && shown <= now && late >= 0.0f;
        last = shown;
    }
    Check(steady, "tijd loopt altijd vooruit en nooit voor op nu");
    Check(s.Map(5u, 100000, shown, late) && shown == 100000, "spel van de partner opnieuw gestart : opnieuw beginnen");
    std::printf("%s\n", s_Wrong == 0 ? "ALLES GOED" : "FOUT");
    return s_Wrong != 0;
}
