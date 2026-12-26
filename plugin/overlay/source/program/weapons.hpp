#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

#include "seqvalue.hpp"
#include "session.hpp"

/*
 * Armes, bouclier, arc, carquois et fourreaux portes, montres sur le personnage du partenaire.
 *
 * Les objets portes sont des acteurs Weapon_* qui suivent Link (d'apres botw-coop,
 * reverse-engineering.md, « Weapons » ; constate ici : arc et carquois a ~1,2 m au-dessus des pieds
 * de Link, NOTES 5.34). La liaison a un os (ModelBindInfo) a ete essayee puis ecartee : la
 * recherche de l'os par son nom echoue sur le Link en jeu (NOTES 5.34).
 *
 * Methode retenue :
 * - joueur local, 10 fois par seconde : acteurs Weapon_* proches de Link et au-dessus de ses pieds
 *   (un objet pose au sol est ignore), matrice de chacun dans le repere de Link ;
 *   le fil reseau les envoie : WPN <emplacement> <crc> <12 valeurs> ;
 * - partenaire : acteur CoopWeapon_<modele> (tools/build_puppet.py) pose chaque image a la meme
 *   place dans le repere du pantin. Le mouvement reel (balancement, arme en main) est reproduit a
 *   10 Hz, independamment des animations du pantin.
 */
namespace coop::weapons {

    constexpr int WornSlots = 6;
    constexpr int SlateSlot = WornSlots;  /* Sheikah Slate (Item_Conductor) : aan de riem of in de hand */
    constexpr int ArrowSlot = WornSlots + 1;  /* pijl op de gespannen boog (NormalArrow, FireArrow...) */
    constexpr int HeldSlot = WornSlots + 2;   /* spullen uit de tas in zijn armen (Item_*), hoogstens HeldSlots */
    constexpr int HeldSlots = 5;
    constexpr int Slots = HeldSlot + HeldSlots;

    struct Pose {
        std::uint32_t m_Crc = 0;   /* CRC32 du nom de l'acteur Weapon_*, 0 = emplacement vide */
        float m_Rel[12] = {};      /* matrice 3x4 (lignes) de l'objet dans le repere de Link */
        std::uint8_t m_Fire = 0;   /* 0 brandt niet, 1 brandt, 2 blauw vuur */
        std::uint8_t m_Hand = 0;   /* 1 linkerhand, 2 rechterhand, 3 riem (Slate) : de ontvanger hangt hem daar aan de pop */
    };

    /*
     * Un emplacement partage entre deux fils (un ecrivain, un lecteur) : verrou par version en mots
     * atomiques (seqvalue.hpp). Lecture bornee : si l'ecrivain est en plein travail a chaque essai, on
     * rend la derniere pose lue (audit Codex 2026-11-16 : l'ancienne lecture pouvait boucler sans fin
     * et copiait une structure ordinaire pendant son ecriture).
     */
    class PoseSlot {
    public:
        void Write(const Pose& p) { m_Value.Store(p); }
        /* Un seul fil lecteur par emplacement (m_LastRead lui appartient). */
        Pose Read() const {
            Pose p;
            for (int attempt = 0; attempt < 64; attempt++)
                if (m_Value.TryLoad(p)) {
                    m_LastRead = p;
                    return p;
                }
            return m_LastRead;
        }
    private:
        SeqValue<Pose> m_Value;
        mutable Pose m_LastRead {};
    };

    /* Ecrit par le fil du jeu (objets du joueur local), lu par le fil reseau. */
    inline PoseSlot g_Local[Slots];
    /* Ecrit par le fil reseau (messages WPN du partenaire), lu par le fil du jeu. */
    inline PoseSlot g_Remote[Slots];
    /*
     * Brandend wapen : elk spel meet zijn eigen vuur (WPN ... <hand> <vuur>), dus doven door regen, water, wegstoppen of breken
     * gaat vanzelf goed. De ander ziet de vlam van het spel op de kopie. Raakt die vlam lang genoeg iets van hout in Links
     * eigen hand, dan steekt het eigen spel dat aan (game::IgniteWood). De kopie heeft zelf geen vuur dat iets doet : ze kan
     * Link niet branden. Wat in de wereld staat (vuurkorf, fakkel in een heiligdom, gras) steekt het spel van de drager zelf
     * aan ; dat is al gedeeld (TRCH, BRND, CAMP).
     */
    /* Wanneer (ms) het laatste bericht met vuur kwam : oud nieuws is uit. Netwerkdraad schrijft, speldraad leest. */
    inline std::atomic<std::uint64_t> g_RemoteFireAt[Slots] {};
    /* m tot de dichtste vlam aan een wapen van deze pop, heel groot als er geen is. Van alle spelers : pops.hpp, FlameDistance. Speldraad. */
    float FlameAt(const float pos[3]);
    /* Brandt het eenhandige wapen van de partner (fakkel) ? Dan houdt de pop het omhoog. Speldraad. */
    bool RemoteWeaponBurns();

    /* Aanval bezig : wapens worden elk beeld gemeten, het netwerk mag ze tussendoor sturen. */
    inline std::atomic<bool> g_LocalFast { false };

    /*
     * Dons (NOTES 5.38, plus envoyes depuis 5.95, encore recus d'un plugin plus ancien) : GIFT <nom>
     * <durabilite> ajoutait l'objet a l'inventaire du partenaire. Depuis 5.95, la meme file porte les
     * objets laches au sol (Drop) et ramasses (Pick).
     */
    struct Gift {
        char m_Name[48] = {};
        int m_Value = 0;
        int m_From = 0;
        std::uint32_t m_BonusFlags = 0;  /* bonus de l'arme (WeaponModifier), 0 = aucun */
        std::int32_t m_BonusValue = 0;
        /*
         * Objets au sol partages (NOTES 5.95) : Drop = objet lache immobile au sol, recree au meme endroit
         * chez le partenaire (GDRP <id> <nom> <x> <y> <z> <durabilite>) ; Pick = l'un des deux a ramasse
         * l'objet (GPCK <id> <joueur qui l'a lache>), l'autre retire sa copie. Gift : ancien don direct.
         */
        enum class Kind : std::uint8_t { Gift, Drop, Pick };
        Kind m_Kind = Kind::Gift;
        std::uint32_t m_DropId = 0;  /* numero donne par le joueur qui a lache l'objet */
        int m_Owner = 0;             /* joueur qui a lache l'objet (Pick) */
        int m_Reason = 0;            /* Pick : 0 ramasse, 1 detruit (disparu pres de son joueur sans entrer dans l'inventaire) */
        bool m_Quiet = false;        /* Drop : GDRX, buit van een vijand of opnieuw gemeld ; zonder melding op het scherm */
        float m_Pos[3] = {};
        coop::session::SpatialScope m_DropScope; /* uniquement la creation d'une copie au sol */
    };

    /* File a un ecrivain et un lecteur (fils differents). */
    class GiftQueue {
    public:
        bool Push(const Gift& g) {
            const std::uint32_t h = m_Head.load(std::memory_order_relaxed);
            if (h - m_Tail.load(std::memory_order_acquire) >= Size)
                return false;
            m_Items[h % Size] = g;
            m_Head.store(h + 1, std::memory_order_release);
            return true;
        }
        bool Pop(Gift& g) {
            const std::uint32_t t = m_Tail.load(std::memory_order_relaxed);
            if (t == m_Head.load(std::memory_order_acquire))
                return false;
            g = m_Items[t % Size];
            m_Tail.store(t + 1, std::memory_order_release);
            return true;
        }
    private:
        static constexpr std::uint32_t Size = 64;
        Gift m_Items[Size];
        std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
    };

    /* Fil du jeu -> fil reseau : dons a envoyer. */
    inline GiftQueue g_GiftOut;
    /* Fil reseau -> fil du jeu : dons recus du partenaire. */
    inline GiftQueue g_GiftIn;

    /* Releve des objets portes par le joueur local, dons. Fil du jeu, chaque image. */
    void OnFrameLocal();

    /* Essai (COOP_TEST_REMOVE_EQUIPPED) : appuis du bouton d'essai 46, lus par le fil du jeu. */
    inline std::atomic<int> g_TestRemoveEquipped { 0 };

    /* Objets du partenaire, poses sur le pantin (puppetMtx : sa matrice de cette image). */
    void OnFramePuppet(std::uintptr_t puppet, const float puppetMtx[12]);

    /* Waar de Slate van de pop nu getekend wordt (wereldmatrix) ; false als hij er niet is. Speldraad. */
    bool PuppetSlate(float out[12]);

    /* Naam van de pijl die Link nu op zijn boog heeft (acteurnaam) ; nullptr : geen. Speldraad. */
    const char* NockedArrow();
    /* De boog die Link echt draagt, in de hand of op zijn rug. Even twee als hij wisselt ; geeft hoeveel. Speldraad. */
    struct WornBow { const char* m_Name; std::uintptr_t m_Actor; };
    int BowsOnLink(WornBow (&out)[2]);

    /* Schild onder de voeten van de partner (surfen) : zijn normaal in het referentiekader van de partner, y omhoog.
       Vals als er geen schild onder zijn voeten ligt. */
    bool RemoteBoardUp(float up[3]);
    /* Plek van zijn boog t.o.v. hemzelf (x links, y omhoog, z voor) ; onwaar : geen boog gemeld. */
    bool RemoteBowAt(float pos[3], float dir[3], bool& inHand); /* dir : waarheen hij schiet */

    /* Voorwerp dat hier net op de grond verscheen (houtbundel uit een stam, trees.cpp) : stil ? dan gedeeld als een
       weggelegd voorwerp, dus een keer op te pakken. false : partner weg of al gedeeld. Spelthread. */
    bool ShareFromWorld(std::uintptr_t actor);
    /*
     * Een vijand ging hier dood. Zijn buit ligt alleen in deze wereld (loot_rules.hpp : een keer buit) ; de ander krijgt hem
     * ook te zien, en wie hem opraapt heeft hem. ownLoot : de ander krijgt zijn eigen buit, dan niets delen. Speldraad.
     */
    void NoteKill(const float pos[3], bool ownLoot);

    /* Le pantin disparait (ou le partenaire part) : retire les objets crees. */
    void RemoveAll(bool deleteActors);
    /* Alles van de pop zo ver oplossen (warp_look.hpp : 0 gewoon, 1 weg). Speldraad, elk beeld dat het verandert. */
    void SetDissolve(float level);

}
