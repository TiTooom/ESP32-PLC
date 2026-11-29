// What the "?" buttons tell, in each language. A part is a paragraph, or a table of two
// columns: what, and what it does.
import type { Language } from "./text.ts";

export const kTopics = [
  "start",
  "access",
  "transfer",
  "simulation",
  "programs",
  "variables",
  "ladder",
  "operands",
  "coils",
  "blocks",
  "grafcet",
  "step",
  "conditions",
  "actions",
  "boxes",
  "code",
  "bench",
  "errors",
  "board",
  "network",
  "autostart",
  "password",
] as const;

export type Topic = (typeof kTopics)[number];

export interface HelpPage {
  title: string;
  parts: (string | [string, string][])[];
}

const en: Record<Topic, HelpPage> = {
  start: {
    title: "How it works",
    parts: [
      "The board is a controller. About every 10 ms it reads its inputs, runs your " +
        "programs, then writes its outputs.",
      [
        ["1. Variables", "name the inputs and outputs of the board"],
        ["2. Programs", "write them in ladder or in GRAFCET"],
        ["3. Transfer", "send the program to the board"],
        ["4. Run", "the program drives the outputs"],
        ["5. Watch", "the values show on the drawing while it runs"],
      ],
      "The program being written is kept in this browser. It is on the board only once " +
        "transferred.",
      "Each “?” explains the part beside it.",
      "This is not a safety controller: emergency stops are wired outside the board.",
    ],
  },
  access: {
    title: "Password",
    parts: [
      "The board has one administrator password, 8 to 64 characters. A new board has " +
        "none: its first visitor creates it.",
      "Forgotten password: once the board has started, hold its BOOT button for 10 " +
        "seconds. This stops the program, erases the password and puts the network " +
        "settings back to factory values. The program is kept.",
      "The connection is not encrypted: use a password that is used nowhere else.",
    ],
  },
  transfer: {
    title: "Working the board",
    parts: [
      [
        ["Read from the board", "shows the program kept by the board; Undo gives yours back"],
        ["Transfer", "sends your program; a running board is stopped first and stays stopped"],
        ["Run", "starts the program of the board: outputs move"],
        ["Stop", "stops at once, without question: outputs go to rest"],
        ["Acknowledge", "after a fault, brings the board back to stopped"],
      ],
      "Everything but Stop asks for a confirmation that names the board.",
      [
        ["Same as the board", "what you see is what the board runs"],
        ["Differs from the board", "you changed something: transfer to apply it"],
        ["Stopped, Running", "state of the board"],
        ["Fault", "something went wrong: outputs are at rest until acknowledged"],
      ],
      "Live values show only when your program is the same as the board’s. After a stop, " +
        "the drawing keeps the last values.",
    ],
  },
  simulation: {
    title: "Simulation",
    parts: [
      "Runs the program shown here in this browser, without the board: nothing is sent " +
        "to it, and no real output moves.",
      [
        ["Run, Pause", "one scan every 10 ms of simulated time; Pause freezes all"],
        ["One scan", "runs the program once"],
        ["Restart", "back to the start: initial values, initial steps"],
        ["Inputs", "click one to switch it on or off"],
        ["Outputs", "lit when the program drives them"],
      ],
      "The drawing is lit as with a board. A change of the program starts it again; a " +
        "program with errors cannot run.",
      "The simulation does not know your wiring, nor how long your board takes: a " +
        "program that runs here may be refused as too slow. Analog inputs stay at zero. " +
        "Try on the board before trusting a program.",
    ],
  },
  programs: {
    title: "Programs",
    parts: [
      "A project holds as many programs as you want, up to 32. They all run at every " +
        "scan, from number 1 downwards. When two write the same variable, the last one " +
        "wins.",
      [
        ["L", "ladder program"],
        ["G", "GRAFCET program"],
        ["+", "new ladder program"],
        ["Square with +", "new GRAFCET program"],
        ["Arrows", "run the program shown earlier or later"],
        ["Cross", "delete the program shown"],
      ],
      "To rename a program, type in its name.",
    ],
  },
  variables: {
    title: "Variables",
    parts: [
      "A variable is a named value, shared by every program.",
      [
        ["Name", "letters, digits and _, not starting with a digit; case does not matter"],
        ["BOOL", "true or false"],
        ["INT", "whole number from -32768 to 32767"],
        ["DINT", "large whole number (32 bits)"],
        ["REAL", "number with decimals"],
        ["TIME", "duration in milliseconds: 2000 is 2 s"],
        ["Address", "%I0 is the first input of the board, %Q0 its first output"],
        ["Initial value", "value when the program starts; none for an address"],
        ["Retained", "kept through a stop and a restart"],
        [
          "From the network",
          "what a network service may do with it: hidden unless chosen. Written from " +
            "the network, an output drives the board, and a bad value can stop it in fault",
        ],
      ],
      "After a power cut during a run, retained values are those of the last stop. A " +
        "changed program starts again from its initial values.",
      "X followed by a number names a GRAFCET step: no variable can take that name " +
        "while the step exists.",
    ],
  },
  ladder: {
    title: "Ladder",
    parts: [
      "A network reads from left to right: contacts let the power through, coils " +
        "receive it. Choose a tool, then click one of the points that appear.",
      [
        ["Contact (C)", "passes while its variable is true"],
        ["Normally closed contact (X)", "passes while its variable is false"],
        ["Comparison (K)", "passes while the comparison holds"],
        ["Block (F)", "timer, counter, edge or memory; its type is chosen beside the tool"],
        ["Coil (B)", "takes the power"],
        ["Negated coil (N)", "takes the opposite of the power"],
        ["Set (S)", "becomes true when powered, and stays"],
        ["Reset (R)", "becomes false when powered, and stays"],
      ],
      "A point on the wire adds before or after. A point below an element adds a branch " +
        "(OR). Drag from below one element to below another for one branch around both.",
      [
        ["Double click or Enter", "change an element"],
        ["Shift + click", "select several elements of a line"],
        ["Delete", "remove the selection"],
        ["Escape", "give up"],
        ["Ctrl+Z, Ctrl+Y", "undo, redo"],
        ["Network number", "move or delete the network"],
      ],
    ],
  },
  operands: {
    title: "What can be typed",
    parts: [
      [
        ["Start", "a variable"],
        ["%I0, %Q0", "an input or an output of the board"],
        ["Delay.Q", "an output of a block"],
        ["X3", "true while GRAFCET step 3 is active"],
        ["12, 2.5, TRUE", "a constant"],
      ],
      "A name that does not exist yet can be created with the button below the fields.",
      "A comparison takes two values of the same kind: =, <> (different), <, <=, >, >=.",
    ],
  },
  coils: {
    title: "Coils",
    parts: [
      [
        ["Coil", "the variable takes the power: true when powered, false otherwise"],
        ["Negated", "the variable takes the opposite"],
        ["Set", "true when powered; nothing happens without power"],
        ["Reset", "false when powered; nothing happens without power"],
      ],
      "A coil writes a variable or an output of the board, never an input.",
      "A network may drive several coils. An element put on the wire of one coil is a " +
        "condition for that coil only.",
      "When a variable is written in several places, the last one run wins.",
    ],
  },
  blocks: {
    title: "Blocks",
    parts: [
      "The wire enters the first input of a block and leaves by its first output. The " +
        "other pins are filled in the form. Times are in milliseconds.",
      [
        ["TON", "on delay: Q is true once IN has been true for PT"],
        ["TOF", "off delay: Q follows IN, and stays true for PT after IN falls"],
        ["TP", "pulse: on a rising edge of IN, Q is true for PT"],
        ["CTU", "counts up the rising edges of CU; Q when CV reaches PV; R resets"],
        ["CTD", "counts down from PV, loaded by LD; Q when CV reaches 0"],
        ["R_TRIG", "Q during one scan when CLK becomes true"],
        ["F_TRIG", "Q during one scan when CLK becomes false"],
        ["SR", "memory: S1 sets, R resets; set wins"],
        ["RS", "memory: S sets, R1 resets; reset wins"],
      ],
      "Each block has its own name. Its outputs are read anywhere as Name.Q or Name.ET.",
    ],
  },
  grafcet: {
    title: "GRAFCET",
    parts: [
      "A sequence: the active steps act, and a transition moves on when its condition " +
        "is true. Choose a tool, then click one of the points that appear.",
      [
        ["Step and transition (E)", "adds both, on a link"],
        ["Choice, OR (O)", "another way, beside a transition or a choice"],
        ["Simultaneous, AND (P)", "another sequence at the same time, beside a step"],
        ["Jump (J)", "goes back or ahead to a step, at the end of a sequence"],
        ["Action (A)", "what a step does, beside it"],
      ],
      "Only places that keep the chart correct are offered. One step is initial (double " +
        "square): the chart starts there.",
      "At each scan, every transition whose steps are active and whose condition is " +
        "true is crossed, once. In a choice, if two conditions are true, both ways are " +
        "taken: make them exclude each other.",
      "A stop forgets the active steps: a run starts again from the initial step.",
    ],
  },
  step: {
    title: "Step",
    parts: [
      "The number, 0 to 999, is unique in the project. Changing it updates the jumps " +
        "and conditions that name it.",
      [
        ["Initial step", "active when the program starts; one for each chart"],
        ["X3", "true while step 3 is active; usable in every program"],
        ["2s/X3", "true once step 3 has been active for 2 seconds"],
      ],
    ],
  },
  conditions: {
    title: "Writing a condition",
    parts: [
      [
        ["Start, %I0, Delay.Q", "true while the boolean is true"],
        ["X3", "true while step 3 is active"],
        ["NOT Stop", "the opposite"],
        ["Start AND Ready", "both"],
        ["Start OR Auto", "at least one"],
        ["Left XOR Right", "one but not both"],
        ["(Start OR Auto) AND NOT Stop", "parentheses group"],
        ["RE(Start)", "during one scan, when Start becomes true"],
        ["FE(Start)", "during one scan, when Start becomes false"],
        ["2s/X3, 500ms/X1, 1m30s/X2", "once the step has been active that long"],
        ["count >= 5, level < 2.5", "a comparison"],
        ["Delay.ET > 1s", "a time compared"],
        ["1, TRUE", "always true"],
      ],
      "NOT comes first, then AND, then XOR, then OR.",
    ],
  },
  actions: {
    title: "Actions",
    parts: [
      [
        ["While the step is active", "true while the step is active, false otherwise"],
        ["Only if", "adds a condition to the above"],
        ["Set to 1", "becomes true once, and stays"],
        ["Set to 0", "becomes false once, and stays"],
        ["On activation (↑)", "when the step becomes active"],
        ["On deactivation (↓)", "when the step is left"],
      ],
      "Delayed action: Only if 2s/X1. Limited action: Only if NOT 2s/X1.",
      "In one chart, a variable is either held by its steps, or set to 1 and 0: not both.",
    ],
  },
  boxes: {
    title: "Code boxes",
    parts: [
      "A box is a block of your own: you list its pins, then write what it does in a " +
        "language close to C.",
      [
        ["Function", "inputs to outputs; keeps nothing from one run to the next"],
        ["Block with memory", "keeps its outputs and memory values"],
        ["Action", "runs only while it has power, or while its step is active"],
        ["Input", "given to the box; its code cannot change it"],
        ["Output", "given back by the box"],
        ["Memory", "kept by the box, seen by it alone"],
      ],
      "In ladder, choose the box beside the block tool. In GRAFCET, give a step an " +
        "action and choose “Run a code box”. Each use has its own name and values.",
      "The code only reaches its pins: pass it what it needs.",
    ],
  },
  code: {
    title: "Writing the code",
    parts: [
      [
        ["pump = level > 80;", "gives a value; ends with ;"],
        ["total += step;", "adds; also -=, *=, /=, ++, --"],
        ["int n = 0; float r;", "local values: bool, int, dint, real or float, time"],
        ["const int N = 8;", "a value that never changes"],
        ["if (a) { ... } else { ... }", "a choice"],
        ["switch (n) { case 1: ... break; default: ... }", "one way for each value"],
        ["break;  continue;", "leaves a loop or a switch; goes to the next turn"],
        ["a &= b;  a |= b;  a ^= b;", "and, or, exclusive or into a boolean"],
        ["for (int i = 0; i < n; i++) ...", "a loop"],
        ["while (c) { ... }   do { ... } while (c);", "turns while c is true"],
        ["&&  ||  !", "and, or, not"],
        ["==  !=  <  <=  >  >=", "comparisons"],
        ["a ? b : c", "b if a is true, else c"],
        ["abs  min  max  limit", "abs(x), min(a, b), limit(low, x, high)"],
        ["(int) r   (real) n", "changes the type"],
        ["500ms  2s  1m30s", "times"],
        ["// ...   /* ... */", "comments"],
      ],
      "Enter keeps the indentation, one level more after a brace or a case. Tab and " +
        "Shift+Tab move the selected lines; Escape leaves the field. “Indent the code” " +
        "puts every line in its place.",
      "A loop whose bounds are not constants goes back at most as often as the loop " +
        "limit of the box, loops inside loops counting all their turns together: one " +
        "time more stops the board in fault, like a division by zero. The board counts every loop at its limit, and refuses a program that " +
        "could then be too long for a scan.",
      "No pointer, no array, no function of your own.",
    ],
  },
  bench: {
    title: "Test bench",
    parts: [
      "Tries this box alone, in the browser. Set its inputs, then run it.",
      [
        ["Run, Pause", "one scan every 10 ms of simulated time"],
        ["One scan", "runs the box once"],
        ["Restart", "memory and outputs back to their start; your inputs stay"],
        ["Activated", "for an action: it runs only while ticked"],
      ],
      "Outputs and memory values show what the box holds after the latest scan.",
      "A time is typed in milliseconds, or as in the code: 5s, 1m30s.",
    ],
  },
  errors: {
    title: "Errors",
    parts: [
      "What keeps the program from running is listed here and marked on the drawing. " +
        "Click a line to go to it.",
      "A program with errors cannot be transferred.",
    ],
  },
  board: {
    title: "The board",
    parts: [
      [
        ["State", "stopped, running or in fault"],
        ["Fault", "the code of the fault, as the board words it"],
        ["Program", "whether the board holds one"],
      ],
      "A warning tells when the access point still has the factory password, or when the " +
        "description of the board has not been checked on it.",
      "Logging out ends your session. Your program stays in this browser.",
    ],
  },
  network: {
    title: "Network",
    parts: [
      "The board joins the network of the site (Ethernet first, else Wi-Fi), or is " +
        "reached by its own access point at 192.168.4.1.",
      [
        ["Web page served on", "from where this page can be opened"],
        ["Open the access point after", "delay without the site network, 5 to 600 s"],
        ["Between two tries", "pause between tries to join Wi-Fi, 10 to 3600 s"],
        ["DHCP", "the network gives the address; else type it, outside 192.168.4.x"],
        ["Access point", "name and password of the board’s own Wi-Fi"],
      ],
      "After a change, the access point stays open until you have logged in through the " +
        "new network: a wrong setting does not lock you out.",
      "Saving ends every session. Passwords are never shown again: leave a field empty " +
        "to keep it. Change the factory password of the access point.",
    ],
  },
  autostart: {
    title: "Start by itself",
    parts: [
      "When ticked, the program of the board runs at each start, after a power cut too, " +
        "even if it had been stopped before. The outputs then move with nobody watching.",
      "It needs a password. After a crash, the board waits in fault instead.",
    ],
  },
  password: {
    title: "Changing the password",
    parts: [
      "8 to 64 characters. A change ends every session.",
      "A session also ends after 30 minutes without use, and after 12 hours. After 5 " +
        "wrong passwords, wait 30 seconds between tries.",
      "Forgotten: hold the BOOT button of the board for 10 seconds.",
    ],
  },
};

const fr: Record<Topic, HelpPage> = {
  start: {
    title: "Comment ça marche",
    parts: [
      "La carte est un automate. Environ toutes les 10 ms, elle lit ses entrées, exécute " +
        "vos programmes, puis écrit ses sorties.",
      [
        ["1. Variables", "nommer les entrées et sorties de la carte"],
        ["2. Programmes", "les écrire en ladder ou en Grafcet"],
        ["3. Transférer", "envoyer le programme à la carte"],
        ["4. Démarrer", "le programme pilote les sorties"],
        ["5. Observer", "les valeurs s’affichent sur le dessin pendant la marche"],
      ],
      "Le programme en cours d’écriture est gardé dans ce navigateur. Il n’est sur la " +
        "carte qu’une fois transféré.",
      "Chaque « ? » explique la partie à côté de lui.",
      "Ce n’est pas un automate de sécurité : les arrêts d’urgence se câblent hors de la " +
        "carte.",
    ],
  },
  access: {
    title: "Mot de passe",
    parts: [
      "La carte a un seul mot de passe administrateur, de 8 à 64 caractères. Une carte " +
        "neuve n’en a pas : son premier visiteur le crée.",
      "Mot de passe oublié : une fois la carte démarrée, tenez son bouton BOOT 10 " +
        "secondes. Cela arrête le programme, efface le mot de passe et remet les réglages " +
        "réseau d’usine. Le programme est conservé.",
      "La liaison n’est pas chiffrée : choisissez un mot de passe utilisé nulle part " +
        "ailleurs.",
    ],
  },
  transfer: {
    title: "Commander la carte",
    parts: [
      [
        ["Lire la carte", "affiche le programme gardé par la carte ; Annuler rend le vôtre"],
        ["Transférer", "envoie votre programme ; une carte en marche est d’abord arrêtée"],
        ["Démarrer", "lance le programme de la carte : les sorties bougent"],
        ["Arrêter", "arrête tout de suite, sans question : sorties au repos"],
        ["Acquitter", "après un défaut, ramène la carte à l’arrêt"],
      ],
      "Tout sauf Arrêter demande une confirmation qui nomme la carte.",
      [
        ["Identique à la carte", "ce que vous voyez est ce que la carte exécute"],
        ["Différent de la carte", "vous avez changé quelque chose : transférez"],
        ["Arrêté, En marche", "état de la carte"],
        ["Défaut", "un problème : sorties au repos jusqu’à l’acquittement"],
      ],
      "Les valeurs en direct ne s’affichent que si votre programme est identique à celui " +
        "de la carte. Après un arrêt, le dessin garde les dernières valeurs.",
    ],
  },
  simulation: {
    title: "Simulation",
    parts: [
      "Exécute le programme affiché dans ce navigateur, sans la carte : rien ne lui est " +
        "envoyé, aucune vraie sortie ne bouge.",
      [
        ["Marche, Pause", "un cycle toutes les 10 ms simulées ; Pause fige tout"],
        ["Un cycle", "exécute le programme une fois"],
        ["Recommencer", "retour au début : valeurs initiales, étapes initiales"],
        ["Entrées", "cliquez pour en activer ou couper une"],
        ["Sorties", "allumées quand le programme les pilote"],
      ],
      "Le dessin s’allume comme avec une carte. Un changement du programme le fait " +
        "recommencer ; un programme avec des erreurs ne tourne pas.",
      "La simulation ne connaît ni votre câblage ni le temps que prend la carte : un " +
        "programme qui tourne ici peut y être refusé car trop lent. Les entrées " +
        "analogiques restent à zéro. Essayez sur la carte avant de vous y fier.",
    ],
  },
  programs: {
    title: "Programmes",
    parts: [
      "Un projet contient autant de programmes que voulu, 32 au plus. Tous s’exécutent à " +
        "chaque cycle, à partir du numéro 1. Si deux écrivent la même variable, le dernier " +
        "gagne.",
      [
        ["L", "programme ladder"],
        ["G", "programme Grafcet"],
        ["+", "nouveau programme ladder"],
        ["Carré avec +", "nouveau programme Grafcet"],
        ["Flèches", "exécuter le programme affiché plus tôt ou plus tard"],
        ["Croix", "supprimer le programme affiché"],
      ],
      "Pour renommer un programme, écrivez dans son nom.",
    ],
  },
  variables: {
    title: "Variables",
    parts: [
      "Une variable est une valeur nommée, commune à tous les programmes.",
      [
        ["Nom", "lettres, chiffres et _, pas de chiffre au début ; la casse ne compte pas"],
        ["BOOL", "vrai ou faux"],
        ["INT", "nombre entier de -32768 à 32767"],
        ["DINT", "grand nombre entier (32 bits)"],
        ["REAL", "nombre à virgule"],
        ["TIME", "durée en millisecondes : 2000 vaut 2 s"],
        ["Adresse", "%I0 est la première entrée de la carte, %Q0 sa première sortie"],
        ["Valeur initiale", "valeur au démarrage du programme ; aucune pour une adresse"],
        ["Rémanente", "gardée à travers un arrêt et un redémarrage"],
        [
          "Depuis le réseau",
          "ce qu’un service réseau peut en faire : cachée sans choix. Écrite par le " +
            "réseau, une sortie pilote la carte, et une mauvaise valeur peut la mettre " +
            "en défaut",
        ],
      ],
      "Après une coupure de courant en marche, les valeurs rémanentes sont celles du " +
        "dernier arrêt. Un programme modifié repart de ses valeurs initiales.",
      "X suivi d’un numéro nomme une étape de Grafcet : aucune variable ne peut prendre " +
        "ce nom tant que l’étape existe.",
    ],
  },
  ladder: {
    title: "Ladder",
    parts: [
      "Un réseau se lit de gauche à droite : les contacts laissent passer le courant, les " +
        "bobines le reçoivent. Choisissez un outil, puis cliquez un des points affichés.",
      [
        ["Contact (C)", "passe quand sa variable est vraie"],
        ["Contact inversé (X)", "passe quand sa variable est fausse"],
        ["Comparaison (K)", "passe quand la comparaison est vraie"],
        ["Bloc (F)", "temporisation, compteur, front ou mémoire ; type à côté de l’outil"],
        ["Bobine (B)", "prend le courant"],
        ["Bobine inversée (N)", "prend l’inverse du courant"],
        ["Mise à 1 (S)", "devient vraie sous courant, et le reste"],
        ["Mise à 0 (R)", "devient fausse sous courant, et le reste"],
      ],
      "Un point sur le fil ajoute avant ou après. Un point sous un élément ajoute une " +
        "branche (OU). Glissez de sous un élément à sous un autre pour une seule branche " +
        "autour des deux.",
      [
        ["Double-clic ou Entrée", "modifier un élément"],
        ["Maj + clic", "choisir plusieurs éléments d’une ligne"],
        ["Suppr", "retirer la sélection"],
        ["Échap", "abandonner"],
        ["Ctrl+Z, Ctrl+Y", "annuler, rétablir"],
        ["Numéro du réseau", "déplacer ou supprimer le réseau"],
      ],
    ],
  },
  operands: {
    title: "Ce qu’on peut écrire",
    parts: [
      [
        ["Start", "une variable"],
        ["%I0, %Q0", "une entrée ou une sortie de la carte"],
        ["Delay.Q", "une sortie d’un bloc"],
        ["X3", "vrai tant que l’étape 3 d’un Grafcet est active"],
        ["12, 2.5, TRUE", "une constante"],
      ],
      "Un nom qui n’existe pas encore se crée avec le bouton sous les champs.",
      "Une comparaison prend deux valeurs de même sorte : =, <> (différent), <, <=, >, >=.",
    ],
  },
  coils: {
    title: "Bobines",
    parts: [
      [
        ["Bobine", "la variable prend le courant : vraie avec, fausse sans"],
        ["Inversée", "la variable prend l’inverse"],
        ["Mise à 1", "vraie sous courant ; rien sans courant"],
        ["Mise à 0", "fausse sous courant ; rien sans courant"],
      ],
      "Une bobine écrit une variable ou une sortie de la carte, jamais une entrée.",
      "Un réseau peut commander plusieurs bobines. Un élément posé sur le fil d’une " +
        "bobine est une condition pour cette bobine seule.",
      "Si une variable est écrite à plusieurs endroits, le dernier exécuté gagne.",
    ],
  },
  blocks: {
    title: "Blocs",
    parts: [
      "Le fil entre par la première entrée du bloc et sort par sa première sortie. Les " +
        "autres broches se remplissent dans la petite fenêtre. Les temps sont en " +
        "millisecondes.",
      [
        ["TON", "retard à l’enclenchement : Q vrai quand IN l’a été pendant PT"],
        ["TOF", "retard au déclenchement : Q suit IN, et reste vrai PT après sa chute"],
        ["TP", "impulsion : au front montant de IN, Q vrai pendant PT"],
        ["CTU", "compte les fronts montants de CU ; Q quand CV atteint PV ; R remet à 0"],
        ["CTD", "décompte depuis PV, chargé par LD ; Q quand CV atteint 0"],
        ["R_TRIG", "Q pendant un cycle quand CLK devient vrai"],
        ["F_TRIG", "Q pendant un cycle quand CLK devient faux"],
        ["SR", "mémoire : S1 met à 1, R à 0 ; la mise à 1 l’emporte"],
        ["RS", "mémoire : S met à 1, R1 à 0 ; la mise à 0 l’emporte"],
      ],
      "Chaque bloc a son nom. Ses sorties se lisent partout : Nom.Q ou Nom.ET.",
    ],
  },
  grafcet: {
    title: "Grafcet",
    parts: [
      "Une séquence : les étapes actives agissent, et une transition fait avancer quand " +
        "sa réceptivité est vraie. Choisissez un outil, puis cliquez un des points " +
        "affichés.",
      [
        ["Étape et transition (E)", "ajoute les deux, sur une liaison"],
        ["Choix, OU (O)", "une autre voie, à côté d’une transition ou d’un choix"],
        ["Simultanées, ET (P)", "une autre séquence en même temps, à côté d’une étape"],
        ["Renvoi (J)", "retourne ou saute à une étape, au bout d’une séquence"],
        ["Action (A)", "ce que fait une étape, à côté d’elle"],
      ],
      "Seules les places qui gardent le grafcet correct sont proposées. Une étape est " +
        "initiale (double carré) : le grafcet démarre là.",
      "À chaque cycle, toute transition dont les étapes sont actives et la réceptivité " +
        "vraie est franchie, une fois. Dans un choix, si deux réceptivités sont vraies, " +
        "les deux voies sont prises : rendez-les exclusives.",
      "Un arrêt oublie les étapes actives : la marche repart de l’étape initiale.",
    ],
  },
  step: {
    title: "Étape",
    parts: [
      "Le numéro, de 0 à 999, est unique dans le projet. Le changer met à jour les " +
        "renvois et les réceptivités qui le nomment.",
      [
        ["Étape initiale", "active au démarrage du programme ; une par grafcet"],
        ["X3", "vrai tant que l’étape 3 est active ; utilisable dans tous les programmes"],
        ["2s/X3", "vrai quand l’étape 3 est active depuis 2 secondes"],
      ],
    ],
  },
  conditions: {
    title: "Écrire une réceptivité",
    parts: [
      [
        ["Start, %I0, Delay.Q", "vrai quand le booléen est vrai"],
        ["X3", "vrai tant que l’étape 3 est active"],
        ["NOT Stop", "l’inverse"],
        ["Start AND Ready", "les deux"],
        ["Start OR Auto", "au moins un"],
        ["Left XOR Right", "l’un mais pas les deux"],
        ["(Start OR Auto) AND NOT Stop", "les parenthèses groupent"],
        ["RE(Start)", "pendant un cycle, quand Start devient vrai"],
        ["FE(Start)", "pendant un cycle, quand Start devient faux"],
        ["2s/X3, 500ms/X1, 1m30s/X2", "quand l’étape est active depuis ce temps"],
        ["count >= 5, level < 2.5", "une comparaison"],
        ["Delay.ET > 1s", "un temps comparé"],
        ["1, TRUE", "toujours vrai"],
      ],
      "NOT passe d’abord, puis AND, puis XOR, puis OR.",
    ],
  },
  actions: {
    title: "Actions",
    parts: [
      [
        ["Tant que l’étape est active", "vrai quand l’étape est active, faux sinon"],
        ["Seulement si", "ajoute une condition à la ligne du dessus"],
        ["Mise à 1", "devient vraie une fois, et le reste"],
        ["Mise à 0", "devient fausse une fois, et le reste"],
        ["À l’activation (↑)", "quand l’étape devient active"],
        ["À la désactivation (↓)", "quand on quitte l’étape"],
      ],
      "Action retardée : Seulement si 2s/X1. Action limitée : Seulement si NOT 2s/X1.",
      "Dans un grafcet, une variable est soit tenue par des étapes, soit mise à 1 et à " +
        "0 : pas les deux.",
    ],
  },
  boxes: {
    title: "Boîtes de code",
    parts: [
      "Une boîte est un bloc à vous : vous listez ses broches, puis écrivez ce qu’elle " +
        "fait dans un langage proche du C.",
      [
        ["Fonction", "des entrées aux sorties ; ne garde rien d’une fois à l’autre"],
        ["Bloc à mémoire", "garde ses sorties et ses valeurs mémoire"],
        ["Action", "tourne seulement alimentée, ou tant que son étape est active"],
        ["Entrée", "donnée à la boîte ; son code ne la change pas"],
        ["Sortie", "rendue par la boîte"],
        ["Mémoire", "gardée par la boîte, vue d’elle seule"],
      ],
      "En ladder, choisissez la boîte à côté de l’outil bloc. En Grafcet, donnez une " +
        "action à une étape et choisissez « Lancer une boîte de code ». Chaque emploi a " +
        "son nom et ses valeurs.",
      "Le code n’atteint que ses broches : passez-lui ce qu’il lui faut.",
    ],
  },
  code: {
    title: "Écrire le code",
    parts: [
      [
        ["pump = level > 80;", "donne une valeur ; finit par ;"],
        ["total += step;", "ajoute ; aussi -=, *=, /=, ++, --"],
        ["int n = 0; float r;", "valeurs locales : bool, int, dint, real ou float, time"],
        ["const int N = 8;", "une valeur qui ne change jamais"],
        ["if (a) { ... } else { ... }", "un choix"],
        ["switch (n) { case 1: ... break; default: ... }", "un chemin par valeur"],
        ["break;  continue;", "sort d’une boucle ou d’un switch ; passe au tour suivant"],
        ["a &= b;  a |= b;  a ^= b;", "et, ou, ou exclusif dans un booléen"],
        ["for (int i = 0; i < n; i++) ...", "une boucle"],
        ["while (c) { ... }   do { ... } while (c);", "tourne tant que c est vrai"],
        ["&&  ||  !", "et, ou, non"],
        ["==  !=  <  <=  >  >=", "comparaisons"],
        ["a ? b : c", "b si a est vrai, sinon c"],
        ["abs  min  max  limit", "abs(x), min(a, b), limit(bas, x, haut)"],
        ["(int) r   (real) n", "change le type"],
        ["500ms  2s  1m30s", "des temps"],
        ["// ...   /* ... */", "commentaires"],
      ],
      "Entrée garde l’indentation, un cran de plus après une accolade ou un case. Tab " +
        "et Maj+Tab déplacent les lignes sélectionnées ; Échap sort du champ. « Indenter " +
        "le code » remet chaque ligne à sa place.",
      "Une boucle dont les bornes ne sont pas constantes revient au plus autant de fois " +
        "que la limite des boucles de la boîte, une boucle dans une boucle comptant " +
        "tous ses tours ensemble : une fois de plus met la carte en défaut, comme une " +
        "division par zéro. La carte compte chaque boucle à sa " +
        "limite, et refuse un programme qui pourrait alors dépasser le cycle.",
      "Ni pointeur, ni tableau, ni fonction à vous.",
    ],
  },
  bench: {
    title: "Banc d’essai",
    parts: [
      "Essaie cette boîte seule, dans le navigateur. Réglez ses entrées, puis lancez.",
      [
        ["Marche, Pause", "un cycle toutes les 10 ms simulées"],
        ["Un cycle", "exécute la boîte une fois"],
        ["Recommencer", "mémoire et sorties au départ ; vos entrées restent"],
        ["Activée", "pour une action : elle ne tourne que cochée"],
      ],
      "Sorties et mémoires montrent ce que la boîte tient après le dernier cycle.",
      "Un temps se tape en millisecondes, ou comme dans le code : 5s, 1m30s.",
    ],
  },
  errors: {
    title: "Erreurs",
    parts: [
      "Ce qui empêche le programme de tourner est listé ici et marqué sur le dessin. " +
        "Cliquez une ligne pour y aller.",
      "Un programme avec des erreurs ne peut pas être transféré.",
    ],
  },
  board: {
    title: "La carte",
    parts: [
      [
        ["État", "arrêtée, en marche ou en défaut"],
        ["Défaut", "le code du défaut, tel que la carte le dit"],
        ["Programme", "la carte en garde-t-elle un"],
      ],
      "Un avertissement dit si le point d’accès a encore le mot de passe d’usine, ou si " +
        "la description de la carte n’a pas été vérifiée dessus.",
      "Se déconnecter ferme votre session. Votre programme reste dans ce navigateur.",
    ],
  },
  network: {
    title: "Réseau",
    parts: [
      "La carte rejoint le réseau du site (Ethernet d’abord, sinon Wi-Fi), ou se joint " +
        "par son propre point d’accès, à l’adresse 192.168.4.1.",
      [
        ["Page web servie sur", "d’où cette page peut être ouverte"],
        ["Ouvrir le point d’accès après", "délai sans réseau du site, de 5 à 600 s"],
        ["Entre deux essais", "pause entre les essais pour rejoindre le Wi-Fi, 10 à 3600 s"],
        ["DHCP", "le réseau donne l’adresse ; sinon saisissez-la, hors 192.168.4.x"],
        ["Point d’accès", "nom et mot de passe du Wi-Fi propre à la carte"],
      ],
      "Après un changement, le point d’accès reste ouvert jusqu’à une connexion par le " +
        "nouveau réseau : un mauvais réglage ne vous enferme pas dehors.",
      "Enregistrer ferme toutes les sessions. Les mots de passe ne sont jamais " +
        "réaffichés : laissez le champ vide pour le garder. Changez le mot de passe " +
        "d’usine du point d’accès.",
    ],
  },
  autostart: {
    title: "Démarrage automatique",
    parts: [
      "Coché, le programme de la carte tourne à chaque démarrage, après une coupure de " +
        "courant aussi, même s’il avait été arrêté. Les sorties bougent alors sans " +
        "personne devant.",
      "Il faut un mot de passe. Après un plantage, la carte attend en défaut.",
    ],
  },
  password: {
    title: "Changer le mot de passe",
    parts: [
      "De 8 à 64 caractères. Un changement ferme toutes les sessions.",
      "Une session se ferme aussi après 30 minutes sans usage, et après 12 heures. Après " +
        "5 mots de passe faux, attendez 30 secondes entre les essais.",
      "Oublié : tenez le bouton BOOT de la carte 10 secondes.",
    ],
  },
};

export const kHelp: Record<Language, Record<Topic, HelpPage>> = { en, fr };
