#pragma once

#include <atomic>
#include <cstdint>

/*
 * De host is weg (besluit van de gebruiker, 23-12-2026) : de gast speelt dan niet alleen verder. Zijn spel staat stil met een
 * melding, gaat door zodra de host terug is, en sluit na vijf minuten. De relay weet wie de host is (HOST, tools/relay.py) :
 * de speler op de pc waar de relay draait. Zonder dat bericht (oudere relay, los spelen) gebeurt hier niets.
 * Voor het sluiten slaat het spel op (besluit 24-12) : meteen bij het begin van het wachten, als de wereld nog loopt en alles
 * nog klopt ; daarna verandert er niets meer. Weigert het spel dan, dan probeert hij het tijdens het wachten opnieuw.
 */
namespace coop::host_wait {

    constexpr std::uint64_t GraceMs = 8000;        /* korte hapering : nog niets doen */
    constexpr std::uint64_t CloseMs = 5 * 60000;   /* zo lang wachten, dan sluit het spel */
    constexpr std::uint64_t BannerMs = 15000;      /* zo lang op de melding wachten voor het spel stilstaat (kort na laden : 12 s) */
    constexpr std::uint64_t AgainMs = 20000;       /* melding toch uit beeld : zo vaak opnieuw vragen */
    constexpr std::uint64_t SaveAgainMs = 1000;    /* het spel mag nu niet opslaan : zo vaak opnieuw vragen */
    constexpr std::uint64_t SaveFirstMs = 3000;    /* zo lang proberen met lopende wereld, dan pas de pauze */
    constexpr std::uint64_t SaveMaxMs = 30000;     /* langer duurt een opslag niet ; dan niet verder wachten */
    constexpr std::uint64_t SaveMenuMs = 60000;    /* menu nog open zo lang voor het sluiten : toch opslaan */
    constexpr int SaveTries = 3;                   /* gevraagd maar niet vastgelegd : hoogstens zo vaak */
    constexpr int CloseSoon = 30;                  /* s : dan zegt de melding dat het spel sluit */

    enum class Host : int { Unknown = -1, NotGuest = 0, Here = 1, Away = 2 }; /* HOST <n> van de relay */

    /* Is de host weg ? Los van het spel, zodat het te testen is (tools/test_host_wait.cpp). */
    class Rules {
    public:
        /* role : role=guest uit de instellingen ; telt tot de relay (of zijn zwijgen) uitsluitsel geeft. */
        constexpr bool Away(std::uint64_t now, bool connected, Host host, bool role) {
            if (!connected || host != Host::Unknown)
                m_UnknownSince = 0;
            else if (m_UnknownSince == 0)
                m_UnknownSince = now;
            if (connected && (host == Host::Here || host == Host::Away))
                m_Guest = m_Told = true;
            if (connected && host == Host::Here)
                m_Met = true;
            /* Zelf de host, of een relay die geen host kent. */
            if ((connected && host == Host::NotGuest) || (m_UnknownSince != 0 && now - m_UnknownSince >= GraceMs))
                m_Told = true, m_Guest = m_Met = false;
            if (!(m_Told ? m_Guest : role) || (connected && host == Host::Here)) {
                m_MissingSince = 0;
                return false;
            }
            if (m_MissingSince == 0)
                m_MissingSince = now;
            return now - m_MissingSince >= GraceMs;
        }

        /* De host was er deze keer al ; anders wacht de gast op het begin, en dan sluit het spel nooit vanzelf. */
        constexpr bool Met() const { return m_Met; }

    private:
        bool m_Told = false, m_Guest = false, m_Met = false;
        std::uint64_t m_MissingSince = 0, m_UnknownSince = 0;
    };

    /* De automatische opslag tijdens een wachttijd. commits : telt de vastgelegde opslagen (saves::ReadEvents). */
    class Save {
    public:
        constexpr void Begin(std::uint32_t commits) { *this = Save {}; m_Commits = commits; }

        /* Elk beeld. active : het spel is aan het opslaan. true : nu vragen, en het antwoord met Answer melden. */
        constexpr bool Step(std::uint64_t now, std::uint32_t commits, bool active) {
            if (commits != m_Commits)
                m_Done = true;
            if (m_AskedAt != 0) {
                if (active && now - m_AskedAt < SaveMaxMs)
                    return false;
                if (active)
                    m_Tries = SaveTries; /* hangt : niet nog eens */
                m_AskedAt = 0;
                m_NextAt = now + SaveAgainMs;
            }
            return !m_Done && !active && m_Tries < SaveTries && now >= m_NextAt;
        }
        constexpr void Answer(std::uint64_t now, bool accepted) {
            m_AskedAt = accepted ? now : 0;
            m_Tries += accepted;
            m_NextAt = now + SaveAgainMs;
        }

        constexpr bool Running() const { return m_AskedAt != 0; } /* wij hebben erom gevraagd en hij loopt nog */
        constexpr bool Done() const { return m_Done; }            /* er is iets vastgelegd sinds Begin */

    private:
        std::uint32_t m_Commits = 0;
        int m_Tries = 0;
        bool m_Done = false;
        std::uint64_t m_AskedAt = 0, m_NextAt = 0;
    };

    /* Sluiten ? Nooit terwijl er geschreven wordt of onze opslag loopt, maar wel met een maximum. */
    constexpr bool CloseNow(std::uint64_t since, std::uint64_t now, bool saving) {
        return now - since >= CloseMs + (saving ? 2 * SaveMaxMs : 0);
    }

    /* Seconden tot het spel sluit, naar boven afgerond. */
    constexpr int SecondsLeft(std::uint64_t since, std::uint64_t now) {
        return now - since >= CloseMs ? 0 : static_cast<int>((CloseMs - (now - since) + 999) / 1000);
    }

    /* De melding (hoogstens notify::BannerChars tekens). */
    constexpr void Message(bool met, int seconds, bool english, char* out, int cap, bool saving = false) {
        int len = 0;
        const char* text = saving ? (english ? "The host is gone. Saving your game..." : "De host is weg. Je spel wordt opgeslagen...")
            : !met ? (english ? "Waiting for the host to join..." : "Wachten tot de host er is...")
            : seconds <= CloseSoon ? (english ? "The host is gone. Game closes in " : "De host is weg. Het spel sluit over ")
                                   : (english ? "The host is gone. Waiting for the host: " : "De host is weg. Wachten op de host: ");
        while (*text != '\0' && len + 1 < cap)
            out[len++] = *text++;
        const char clock[] = { static_cast<char>('0' + seconds / 60 % 10), ':', static_cast<char>('0' + seconds % 60 / 10),
                               static_cast<char>('0' + seconds % 10), '\0' };
        for (const char* p = clock; met && !saving && *p != '\0' && len + 1 < cap; ++p)
            out[len++] = *p;
        out[len] = '\0';
    }

    /* Hetzelfde in het tekstvak onder de minimap (23 tekens). */
    constexpr void Short(bool met, int seconds, bool english, char* out, int cap, bool saving = false) {
        const char* text = saving ? (english ? "Saving your game" : "Spel wordt opgeslagen")
            : !met ? (english ? "Waiting for the host" : "Wachten op de host") : english ? "Host gone: " : "Host weg: ";
        int len = 0;
        while (*text != '\0' && len + 1 < cap)
            out[len++] = *text++;
        char full[64] = {};
        Message(met, seconds, english, full, sizeof(full));
        int from = 0;
        while (full[from] != '\0')
            from++;
        for (from -= 4; met && !saving && full[from] != '\0' && len + 1 < cap; from++) /* alleen de klok : "4:59" */
            out[len++] = full[from];
        out[len] = '\0';
    }

    /* Netwerkdraad schrijft. */
    inline std::atomic<bool> g_Connected { false };   /* toegelaten tot de sessie */
    inline std::atomic<Host> g_Host { Host::Unknown };

    /* Knoppen tijdens het wachten : alles (Free), alleen een open menu sluiten (MenuOnly), of niets (None). */
    enum class Pads : int { Free, MenuOnly, None };
    inline std::atomic<Pads> g_Pads { Pads::Free };
    /* Tot het spel echt stilstaat telt geen enkele klap (player_damage.cpp). */
    inline bool Waiting() { return g_Pads.load(std::memory_order_relaxed) != Pads::Free; }

    /* Tekst van nu voor de staande melding (notify::UpdateShownText). */
    void Text(char* out, int cap, bool brief = false);

    /* Speldraad, elk beeld, ook buiten de wereld. */
    void OnFrame();

}
