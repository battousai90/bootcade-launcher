// src/ControllerManager.h
#pragma once
#include "ControllerConfig.h"
#include <string>
#include <vector>
#include <map>

struct JoystickInfo {
    std::string path;        // /dev/input/js0
    std::string name;
    int num_buttons = 0;
    int num_axes    = 0;
};

class ControllerManager {
public:
    // Scan /dev/input/js* and return available joysticks
    static std::vector<JoystickInfo> list_devices();

    // Open a joystick device in non-blocking mode. Returns fd >= 0 or -1.
    static int  open_device(const std::string& path);
    static void close_device(int fd);

    // Non-blocking poll. Returns true and fills 'result' if a button press
    // or significant axis movement was detected.
    static bool poll_event(int fd, InputBinding& result);

    /* Lecture BRUTE d'un evenement, pour l'ecran de test.
     *
     * poll_event ne rend que ce qui sert a poser une liaison : il jette les
     * relachements et tout ce qui bouge moins que la zone morte. Un panneau
     * de test doit au contraire montrer chaque appui, chaque relachement et
     * la position exacte de chaque axe. */
    struct RawInput {
        bool is_axis = false;
        int  index   = -1;
        int  value   = 0;   // bouton : 0 ou 1 ; axe : -32767 a 32767
    };
    static bool poll_raw(int fd, RawInput& out);

    /* Ce qu'est chaque axe de la manette, dans la numerotation de Bootcade.
     *
     * Une case par axe : le code ABS_* de Linux (ABS_X = stick gauche
     * horizontal, ABS_RX = stick droit, ABS_HAT0X = croix...), ou -1 quand on
     * ne sait pas. Sous Linux c'est la table de joydev (JSIOCGAXMAP). Sous
     * Windows, winmm ne dit que X, Y et Z avec certitude, et Bootcade range
     * toujours le chapeau en 6 et 7 : le reste est -1. Vide si la manette
     * n'est pas lisible. */
    static std::vector<int> axis_codes(const std::string& device_path);

    /* Le second stick par defaut : le stick droit de la manette.
     *
     * Une direction du stick droit que le joueur n'a pas liee lui-meme part
     * sur l'axe ABS_RX / ABS_RY de sa manette, comme MAME et FBNeo le
     * proposent d'eux-memes sur une manette standard. Rien n'est ajoute si
     * la manette n'a pas de stick droit reconnu. Les ecrivains de fichiers
     * l'appliquent a une COPIE du profil : ce qui est enregistre ne change
     * pas. */
    static void fill_right_stick(PlayerConfig& player);

    /* La commande analogique d'un joueur qui ne l'a pas reglee lui-meme.
     *
     * Choisie d'apres ce que la manette BRANCHEE annonce, pas d'apres un
     * numero d'axe fixe : direction et visee sur le stick gauche (ou le
     * volant), accelerateur et frein sur les pedales d'un volant ou sur les
     * gachettes analogiques d'une manette qui en a (Z/RZ a cote de RX/RY).
     * Une manette sans gachette analogique, comme une copie de DualShock 3
     * dont Z/RZ sont le stick droit, n'a pas d'accelerateur par defaut.
     * Quand la manette ne dit pas tout (Windows, manette debranchee), on
     * garde les numeros habituels. */
    static AnalogBinding default_analog(const PlayerConfig& player, AnalogRole role);

    /* Les profils fournis : un par famille de jeux.
     *
     * Construits a partir d'un profil deja regle (le profil actif), pour
     * reprendre SA manette et SES numeros de boutons : « Fighting » remet la
     * disposition a six boutons des bornes, « Neo Geo / Shoot'em up » range
     * les quatre boutons principaux sous le pouce, « Twin-stick » deplace au
     * stick gauche et tire au stick droit, « Racing » pose volant et pedales,
     * « Keyboard and mouse » vise et tire a la souris (pistolets, trackballs,
     * spinners), « Keyboard » joue sans manette. Dans l'ordre d'affichage. */
    static std::vector<std::pair<std::string, ControllerConfig>>
        builtin_profiles(const ControllerConfig& base);

    // ── Single-config persistence (legacy / backward-compat) ─────────────
    // Reads/writes only the "controllers" key in config_path.
    static void load_config(ControllerConfig& out,  const std::string& config_path);
    static void save_config(const ControllerConfig& cfg, const std::string& config_path);

    // ── Profile persistence ───────────────────────────────────────────────
    // "controller_profiles" + "active_controller_profile" keys in config_path.
    // On first call, migrates old "controllers" key → "Default" profile.
    static void load_profiles(std::map<std::string, ControllerConfig>& profiles,
                               std::string& active_name,
                               const std::string& config_path);

    static void save_profiles(const std::map<std::string, ControllerConfig>& profiles,
                               const std::string& active_name,
                               const std::string& config_path);

    // Write FBNeo per-player input defaults (p1defaults.ini / p2defaults.ini)
    // and update szPlayerDefaultIni entries in fbneo.ini.
    // fbneo_config_dir is typically ~/.local/share/fbneo/config
    static void write_fbneo_config(const ControllerConfig& cfg,
                                   const std::string& fbneo_config_dir);

    // Returns ~/.local/share/fbneo/config (does NOT create the directory)
    static std::string get_fbneo_config_dir();

    // Unbind player-2 Coin/Start in config/games/<rom>.ini when FBNeo has
    // mapped them to the SAME physical button as player 1.
    //
    // FBNeo's own defaults do exactly that on a single-pad setup, and the
    // result is unplayable: one press of Coin inserts two credits, one press
    // of Start begins a two-player game.
    //
    // Repairing the file afterwards is the only workable approach. Writing a
    // correct .ini up front does not work: FBNeo does not merge a partial
    // file with its defaults, it blanks every input the file omits : verified
    // by trying it, which wiped Coin 1, Start 1 and the whole D-pad.
    //
    // Only rewrites a binding that genuinely duplicates player 1's. A real
    // second pad maps to a different device id and is left untouched.
    static void fix_player2_input_conflicts(const std::string& fbneo_rom_name);

    /* Les manettes d'un jeu, d'apres ce qui est branche AUJOURD'HUI.
     *
     * Un .ini note chaque manette par sa POSITION dans la liste de l'ordinateur
     * (joystick 0, 1...). Quand une manette est debranchee, ou que l'ordre
     * change, ces numeros ne designent plus la bonne : le joueur 1 pointe sur
     * un pad qui n'existe plus et plus rien ne repond.
     *
     * Avant le lancement, les commandes de chaque joueur prennent le numero de
     * SA manette, retrouvee par son nom (adopt_plugged_pads). Un joueur 1 sans
     * manette joue au clavier, avec les touches d'origine de FBNeo ; un
     * joueur 2 sans manette n'a rien. Quand tout est deja en place, aucun
     * fichier n'est touche. Le fichier d'origine est garde a cote
     * (<rom>.ini.bcslots) et remis apres la sortie du jeu : rien ne depend de
     * ce que le fichier contenait, un autre ordre au prochain lancement donne
     * la bonne reponse a ce moment-la. */
    static void use_current_devices(const std::string& fbneo_rom_name,
                                    const ControllerConfig& cfg,
                                    const std::vector<JoystickInfo>& present);
    static void put_back_saved_devices(const std::string& fbneo_rom_name);

    /* Les commandes changees dans le menu de FinalBurn Neo.
     *
     * Le lancement repart toujours du profil : c'est ce qui permet de changer
     * de manette. Ce que le joueur a change dans le jeu est donc repere a la
     * sortie (put_back_saved_devices), garde par jeu, joueur et manette dans
     * game_controls.json, et repose sur le profil au lancement suivant
     * (use_current_devices). Oublie quand le joueur remet le jeu a zero ou lui
     * choisit un profil dans Bootcade. */
    static void forget_game_changes(const std::string& fbneo_rom_name);

    // Rapproche un profil des manettes branchees : chaque joueur retrouve SA
    // manette par son nom, quelle que soit sa position dans la liste. Une
    // manette absente voit son chemin vide (le nom reste, pour son retour).
    static void adopt_plugged_pads(ControllerConfig& cfg, const std::vector<JoystickInfo>& present);

    // Bind the analog inputs of config/games/<rom>.ini to the pad.
    //
    // Needed because a whole family of games has no digital directions at all.
    // FBNeo leaves their analog inputs on the keyboard arrows : Out Run ships
    // as `input "Steering" slider 0xcb 0xcd`, which is why the pad steers
    // nothing. Nothing the launcher writes to p1defaults.ini can help: those
    // defaults are named "P1 Left" and this game has no such input.
    //
    // Rewritten in place, on the complete file, for the same reason as
    // fix_player2_input_conflicts: FBNeo does not merge a partial .ini, it
    // blanks every input the file omits.
    static void apply_analog_bindings(const std::string& fbneo_rom_name,
                                      const ControllerConfig& cfg);

    // Ecrit les liaisons NUMERIQUES d'un profil dans config/games/<rom>.ini,
    // et seulement la : un profil choisi POUR UN JEU ne doit pas toucher a
    // p1defaults.ini, qui vaut pour tous les autres.
    //
    // FBNeo applique ses defauts par identite canonique ("p1 fire 3"), qui
    // n'est PAS ecrite dans le .ini : on n'y trouve que le nom d'affichage
    // ("P1 Button C", "P1 Strong Punch"). Mais le fichier liste les entrees
    // dans l'ordre du pilote, et c'est cet ordre qui numerote les boutons :
    // le N-ieme bouton d'action du joueur est "fire N". Coin, Start et les
    // directions se reconnaissent a leur nom ; tout le reste (DIP, Service,
    // Reset, analogique, macros) est laisse tel quel.
    //
    // Fichier reecrit en entier, comme les deux fonctions ci-dessus. Rend le
    // nombre de lignes modifiees, ou -1 si le jeu n'a pas encore de .ini :
    // il n'existe qu'apres un premier lancement.
    static int write_game_config(const ControllerConfig& cfg,
                                 const std::string& fbneo_rom_name);

    // Profil de manette assigne a un jeu, dans config.json sous
    // "game_controller_profiles" : { "<rom>": "<profil>" }. Un profil vide
    // retire l'assignation. Le lancement lit cette table pour savoir quel
    // profil appliquer, et la reapplique a la sortie du jeu : FBNeo reecrit
    // le .ini en quittant, et un « Reset game settings » l'efface.
    static std::map<std::string, std::string> load_game_profiles(const std::string& config_path);
    static void set_game_profile(const std::string& config_path,
                                 const std::string& fbneo_rom_name,
                                 const std::string& profile_name);

    // Which role a game's analog input name plays, or COUNT if unrecognised.
    // Public so the dialog can show the player what a role actually covers.
    static AnalogRole analog_role_for_input(const std::string& fbneo_input_name);

    // Code touche de l'emulateur depuis le code materiel d'un evenement GTK,
    // ou -1 si la touche n'a pas d'equivalent. Voir l'implementation pour
    // pourquoi la traduction n'est pas une simple soustraction.
    static int fbneo_key_from_gtk(unsigned hardware_keycode);

    // La reciproque, pour retrouver quelle touche du clavier du joueur porte
    // un code donne. Rend 0 si le code n'a pas d'equivalent.
    static unsigned gtk_keycode_from_fbneo(int fbneo_key);
};
