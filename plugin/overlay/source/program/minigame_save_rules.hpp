#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

/*
 * Regels van minigame_guard, zonder spel erbij (tools/test_minigame_save.cpp). Doel : een minigame verandert de gewone save nooit,
 * ook niet bij een crash, stroomuitval, sluiten of het wegvallen van de host.
 *   1. Het spel slaat gewoon op. Pas als dat vastligt gaat de afscherming aan, en pas als de server weet dat er niets meer gedeeld
 *      wordt mag de minigame beginnen. Tot dat moment is er niets veranderd.
 *   2. Afgeschermd : het spel mag niet opslaan (isSaveBlocked), en wat toch geschreven wordt gaat naar save:/coop-mini. Lezen gaat
 *      gewoon uit save:/coop.
 *   3. Eruit : het spel laadt zelf het punt van stap 1. Afscherming pas uit als dat gelezen is, het laadscherm geweest is en tas,
 *      geld, harten en stamina gelijk zijn aan die van voor de minigame. Anders blijft alles dicht.
 *   4. Twee keer geladen en twee keer anders : dan staat het zo in de save, nog eens laden helpt niet. Er wordt niets meer
 *      geladen, opgeslagen of gedeeld ; de speler hoort dat hij zelf een save kan laden (die telt dan) of het spel kan sluiten.
 * Na een crash is er dus niets terug te zetten : save:/coop is die van stap 1.
 */
namespace coop::minigame_save {

    /* ---- Waar gaat een schrijfactie heen ---- */
    constexpr const char* MiniRoot = "save:/coop-mini";

    /* rest : pad zonder "save:/" (en zonder "coop/" ervoor). Onwaar : te lang. */
    inline bool MiniPath(const char* rest, char* out, std::size_t cap) {
        if (std::strncmp(rest, "coop/", 5) == 0)
            rest += 5;
        const int n = std::snprintf(out, cap, "%s/%s", MiniRoot, rest);
        return n > 0 && static_cast<std::size_t>(n) < cap;
    }

    /* Bij de eerste kopie : wat van ons is hoort niet in save:/coop. */
    inline bool SkipSeed(const char* name) {
        return std::strcmp(name, "coop") == 0 || std::strncmp(name, "coop_", 5) == 0 || std::strcmp(name, "coop-mini") == 0
            || std::strcmp(name, "seeded") == 0;
    }

    /* ---- Wat gelijk moet zijn voor en na ---- */
    struct Belongings {
        bool m_Known = false;
        int m_Hearts = 0;             /* maximum, kwarten */
        int m_Stamina = 0;            /* maximum, 1000 : een wiel */
        int m_Rupees = 0;
        int m_Items = 0;
        std::uint64_t m_Pouch = 0;    /* som van ItemHash : de volgorde telt niet */

        constexpr bool operator==(const Belongings&) const = default;
    };

    constexpr std::uint64_t Mix(std::uint64_t h, std::uint64_t v) {
        for (int i = 0; i < 8; i++, v >>= 8)
            h = (h ^ (v & 0xff)) * 0x100000001b3ull;
        return h;
    }

    /* Duurzaamheid en verf (soort 0, 1, 3 en 4 tot 6) tellen niet : het spel werkt die bij het opslaan soms zelf nog bij. */
    constexpr std::uint64_t ItemHash(const char* name, int type, int value, std::uint32_t bonus, int bonusValue) {
        std::uint64_t h = 0xcbf29ce484222325ull;
        for (; *name != '\0'; name++)
            h = Mix(h, static_cast<unsigned char>(*name));
        h = Mix(h, static_cast<std::uint64_t>(type));
        h = Mix(h, type == 2 || type >= 7 ? static_cast<std::uint64_t>(value) : 0);
        h = Mix(h, bonus);
        return Mix(h, static_cast<std::uint64_t>(bonusValue));
    }

    /* ---- Zijn bogen, stuk voor stuk ---- */

    /* Aantal, soort en bonus zitten al in ItemHash : anders blijft alles dicht. Hier ook hoe heel ze zijn, voor het logboek. */
    struct BowItem {
        std::uint32_t m_Name = 0;     /* Crc32 van de naam */
        int m_Life = 0;
        std::uint32_t m_Bonus = 0;
        int m_BonusValue = 0;

        constexpr bool operator==(const BowItem&) const = default;
    };

    struct Bows {
        static constexpr int Max = 32;  /* het spel heeft er hooguit 14 */
        BowItem m_Item[Max] = {};
        int m_Count = 0;

        constexpr void Add(const BowItem& bow) {
            if (m_Count < Max)
                m_Item[m_Count] = bow;
            m_Count++;
        }

        /* Hoeveel van deze bogen zitten er niet precies zo in de andere lijst ? De volgorde telt niet. */
        constexpr int Missing(const Bows& other) const {
            bool used[Max] = {};
            int missing = m_Count > Max ? m_Count - Max : 0;
            for (int i = 0; i < m_Count && i < Max; i++) {
                bool found = false;
                for (int k = 0; k < other.m_Count && k < Max && !found; k++)
                    if (!used[k] && other.m_Item[k] == m_Item[i])
                        found = used[k] = true;
                missing += !found;
            }
            return missing;
        }

        constexpr bool Same(const Bows& other) const { return m_Count == other.m_Count && Missing(other) == 0; }
        constexpr int Life() const {
            int sum = 0;
            for (int i = 0; i < m_Count && i < Max; i++)
                sum += m_Item[i].m_Life;
            return sum;
        }
    };

    /* ---- Verloop ---- */
    enum class Phase : int {
        Idle,
        Asking,      /* mag het spel nu opslaan ? */
        Committing,  /* gevraagd, wachten tot het vastligt */
        Closing,     /* afgeschermd, wachten tot de server het weet */
        Ready,
        Refused,
        Loading,     /* het spel moet het punt van stap 1 laden */
        Arriving,    /* gelezen, wachten op de wereld */
        Stuck,       /* terugladen lukt niet : alles blijft dicht. GaveUp : wachten op de speler, anders af en toe nog eens vragen */
    };

    /* Wat minigame_guard.cpp dit beeld moet doen. */
    enum class Do : int { Nothing, AskSave, Isolate, AskLoad, Compare, Release, Warn };

    /* Waarom het nu niet kan. Tot en met Blocked gaat het vanzelf over (of kan de speler er iets aan doen) : dan wachten we. */
    enum class Why : int { None, Loading, Event, Menu, Saving, Blocked, Game, Pouch, AutoOff, OldServer, NoSave };
    constexpr bool Passes(Why why) { return why < Why::Pouch; }

    struct In {
        std::uint64_t m_Now = 0;
        Why m_Why = Why::None;            /* alleen als m_CanStart onwaar is */
        bool m_CanStart = false;          /* wereld klaar, geen filmpje, menu, teleport of opslag bezig */
        bool m_WorldReady = false;
        bool m_SaveBusy = false;
        bool m_ServerKnows = false;       /* geen verbinding, of de server heeft gehoord dat er niets gedeeld wordt */
        std::uint32_t m_Commits = 0;
        int m_CommittedSlot = -1;
        std::uint32_t m_Reads = 0;        /* game_data.sav gelezen */
        int m_ReadSlot = -1;
        std::uint32_t m_World = 0;        /* andere spelstand of een nieuw spel (saves::WorldMark, load) ; lezen VOOR m_Reads */
    };

    class Guard {
    public:
        static constexpr std::uint64_t CommitMs = 30000, CloseMs = 10000, LoadMs = 10000, ArriveMs = 90000, StuckMs = 30000, RemindMs = 60000, WaitMs = 20000, AgainMs = 1000;
        static constexpr int MaxLoads = 6, MaxDifferent = 2;

        constexpr Phase Now() const { return m_Phase; }
        constexpr int Slot() const { return m_Slot; }
        constexpr bool Isolated() const { return m_Isolated; }
        constexpr Why Reason() const { return m_Why; }        /* Asking : waar we op wachten ; Refused : waarom niet */
        constexpr bool OwnLoad() const { return m_OwnLoad; }
        constexpr bool GaveUp() const { return m_Phase == Phase::Stuck && m_Different >= MaxDifferent; }

        constexpr void Enter() {
            if (m_Phase == Phase::Idle)
                *this = Guard {}, m_Phase = Phase::Asking;
        }

        constexpr void Leave() {
            if (m_Phase == Phase::Refused || m_Phase == Phase::Asking || m_Phase == Phase::Committing)
                m_Phase = Phase::Idle;     /* er is niets veranderd ; een lopende opslag maakt het spel zelf af */
            else if (m_Phase == Phase::Closing)
                m_LeaveEarly = true;       /* nog niets begonnen : alleen de afscherming eraf */
            else if (m_Phase == Phase::Ready)
                StartLoading();
        }

        constexpr Do Step(const In& in) {
            switch (m_Phase) {
                case Phase::Asking:
                    if (m_At == 0)
                        m_At = in.m_Now;
                    if (!in.m_CanStart || in.m_SaveBusy) {
                        m_Why = in.m_CanStart ? Why::Saving : in.m_Why;
                        return !Passes(m_Why) || in.m_Now - m_At > WaitMs ? Refuse() : Do::Nothing;
                    }
                    if (in.m_Now < m_Again)
                        return Do::Nothing;
                    m_Commits = in.m_Commits;
                    m_World = in.m_World;
                    return Do::AskSave;
                case Phase::Committing:
                    if (in.m_World != m_World || !in.m_WorldReady || in.m_Now - m_At > CommitMs)
                        return Refuse();
                    if (in.m_Commits == m_Commits || in.m_SaveBusy)
                        return !in.m_SaveBusy && in.m_Now - m_At > 5000 ? Refuse() : Do::Nothing; /* klaar zonder vastgelegd punt */
                    if (in.m_CommittedSlot < 0)
                        return Refuse();
                    m_Slot = in.m_CommittedSlot;
                    m_Isolated = true;
                    Go(Phase::Closing, in);
                    return Do::Isolate;
                case Phase::Closing:
                    if (in.m_World != m_World)
                        return Own(in);
                    if (m_LeaveEarly || in.m_Now - m_At > CloseMs) {
                        m_Phase = m_LeaveEarly ? Phase::Idle : Phase::Refused;
                        m_Isolated = false;
                        return Do::Release;
                    }
                    if (in.m_ServerKnows)
                        m_Phase = Phase::Ready;
                    return Do::Nothing;
                case Phase::Ready:
                    /* Zelf geladen, na een Game Over of een nieuw spel : de minigame is voorbij, wat er nu geladen wordt telt. */
                    return in.m_World != m_World ? Own(in) : Do::Nothing;
                case Phase::Loading:
                case Phase::Stuck:
                    if (GaveUp()) {
                        if (in.m_Reads != m_Reads || in.m_World != m_World)
                            return Own(in);
                        if (!in.m_WorldReady || in.m_Now - m_At < RemindMs)
                            return Do::Nothing;
                        m_At = in.m_Now;
                        return Do::Warn;
                    }
                    if (m_Asked && in.m_Reads != m_Reads) {
                        if (in.m_ReadSlot != m_Slot)
                            return Own(in);
                        Go(Phase::Arriving, in);
                        m_World = in.m_World;
                        m_Away = !in.m_WorldReady;
                        return Do::Nothing;
                    }
                    if (in.m_World != m_World)
                        return Own(in);
                    if (in.m_SaveBusy || !in.m_WorldReady || (m_Asked && in.m_Now - m_At < (m_Phase == Phase::Stuck ? StuckMs : LoadMs)))
                        return Do::Nothing;
                    if (m_Phase == Phase::Loading && m_Loads >= MaxLoads)
                        return Fail(in);
                    m_Asked = true;
                    m_Loads++;
                    m_Reads = in.m_Reads;
                    m_At = in.m_Now;
                    return Do::AskLoad;
                case Phase::Arriving:
                    if (!in.m_WorldReady)
                        m_Away = true;
                    /* Zonder laadscherm staat de oude wereld er nog. Alleen een nieuw spel kan al geladen hebben voor we het zagen. */
                    if (!in.m_WorldReady || in.m_SaveBusy)
                        return Do::Nothing;
                    if (!m_Away) {
                        if (in.m_Now - m_At < ArriveMs)
                            return Do::Nothing;
                        if (!m_OwnLoad) {
                            m_Phase = Phase::Loading;
                            m_Asked = false;
                            m_World = in.m_World;
                            return Do::Nothing;
                        }
                    }
                    if (!m_OwnLoad)
                        return Do::Compare;
                    return Free();
                default:
                    return Do::Nothing;
            }
        }

        /* Antwoord op AskSave. */
        constexpr void Saved(std::uint64_t now, bool accepted) {
            if (m_Phase != Phase::Asking)
                return;
            if (accepted) {
                m_Phase = Phase::Committing;
                m_At = now;
                m_Why = Why::Game;      /* gaat het hierna nog mis, dan is het niet meer waar we op wachtten */
                return;
            }
            /* Vaak is het zo weer over : elke seconde nog eens, tot WaitMs. */
            m_Why = Why::Game;
            m_Again = now + AgainMs;
            if (now - m_At > WaitMs)
                m_Phase = Phase::Refused;
        }

        /* Antwoord op Compare. */
        constexpr Do Compared(const In& in, bool same) {
            if (m_Phase != Phase::Arriving)
                return Do::Nothing;
            if (same)
                return Free();
            m_World = in.m_World;
            if (++m_Different >= MaxDifferent)
                return Fail(in);
            m_Phase = Phase::Loading;
            m_Asked = false;
            m_Loads = 0;
            return Do::Nothing;
        }

    private:
        constexpr void Go(Phase phase, const In& in) {
            m_Phase = phase;
            m_At = in.m_Now;
        }
        constexpr Do Refuse() {
            m_Phase = Phase::Refused;
            return Do::Nothing;
        }
        constexpr void StartLoading() {
            m_Phase = Phase::Loading;
            m_Asked = false;
            m_Loads = 0;
        }
        constexpr Do Own(const In& in) {
            m_OwnLoad = true;
            m_Away = !in.m_WorldReady;
            m_World = in.m_World;
            Go(Phase::Arriving, in);
            return Do::Nothing;
        }
        constexpr Do Fail(const In& in) {
            const bool first = !m_Warned;
            m_Warned = m_Asked = true;
            Go(Phase::Stuck, in);
            m_Reads = in.m_Reads;
            return first ? Do::Warn : Do::Nothing;
        }
        constexpr Do Free() {
            m_Phase = Phase::Idle;
            m_Isolated = false;
            return Do::Release;
        }

        Phase m_Phase = Phase::Idle;
        bool m_Isolated = false, m_LeaveEarly = false, m_OwnLoad = false, m_Asked = false, m_Away = false, m_Warned = false;
        int m_Slot = -1, m_Loads = 0, m_Different = 0;
        std::uint32_t m_Commits = 0, m_Reads = 0, m_World = 0;
        std::uint64_t m_At = 0, m_Again = 0;
        Why m_Why = Why::None;
    };

}
