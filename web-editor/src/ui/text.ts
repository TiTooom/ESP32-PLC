// The words of the page, in each language.

const en = {
  language: "Français", // on the button that leads to the other language
  loading: "Loading…",
  unreachable: "The board does not answer. New attempts are made.",
  retry: "Try now",
  refusedPage:
    "The board refuses this page. Open it by the IP address of the board, for example " +
    "http://192.168.4.1, from a network that serves the web.",
  otherVersion: "This page does not match the firmware of the board. Load it again.",
  reload: "Load again",
  createTitle: "Choose the administrator password",
  createHelp:
    "This board has no password yet. 8 to 64 characters. The connection is not " +
    "encrypted: use a password that is used nowhere else.",
  loginTitle: "Log in",
  password: "Password",
  repeated: "Same password again",
  create: "Create",
  logIn: "Log in",
  logOut: "Log out",
  damagedTitle: "Password unreadable",
  damagedHelp:
    "Hold the BOOT button of the board for 10 seconds. This clears the password and " +
    "the network settings and stops the program, which is kept.",
  passwordShort: "Password too short: 8 characters at least.",
  passwordLong: "Password too long: 64 characters at most, fewer with accents or symbols.",
  passwordCharacters: "The password holds a character that cannot be used.",
  passwordMismatch: "The two passwords differ.",
  passwordRefused: "The board refuses this password.",
  passwordExists:
    "A password has just been created. If it was not you, hold the BOOT button of the " +
    "board for 10 seconds, then check the program and the automatic start.",
  logoutUnconfirmed:
    "The board did not confirm the logout: the session lasts until 30 minutes without use.",
  createForbidden:
    "The board is already set up but has no password: hold its BOOT button for 10 " +
    "seconds, then create one.",
  wrongPassword: "Wrong password.",
  wait: "Too many wrong passwords. Wait {seconds} s.",
  sessionEnded: "The session has ended. Log in again.",
  badAnswer: "The answer of the board cannot be read.",
  forbidden: "The board refuses this request.",
  running: "Stop the program first.",
  boardBusy: "The board is busy. Try again.",
  writeFailed: "The board could not write to its memory.",
  failed: "The action failed.",
  state: "State",
  STARTING: "Starting",
  STOP: "Stopped",
  RUN: "Running",
  FAULT: "Fault",
  fault: "Fault",
  program: "Program",
  programPresent: "Loaded",
  programNone: "None",
  stale: "No answer from the board: what is shown is old.",
  notVerified: "This board profile has not been verified on the board.",
  factoryPassword:
    "The access point still has the factory password, the same on every board.",
  noEditor: "The ladder editor is not written yet.",
  noSafety: "This is not a safety controller.",
};

export type TextKey = keyof typeof en;

const fr: Record<TextKey, string> = {
  language: "English",
  loading: "Chargement…",
  unreachable: "La carte ne répond pas. De nouveaux essais ont lieu.",
  retry: "Essayer maintenant",
  refusedPage:
    "La carte refuse cette page. Ouvrez-la par l'adresse IP de la carte, par exemple " +
    "http://192.168.4.1, depuis un réseau qui sert le web.",
  otherVersion: "Cette page ne correspond pas au logiciel de la carte. Rechargez-la.",
  reload: "Recharger",
  createTitle: "Choisir le mot de passe administrateur",
  createHelp:
    "Cette carte n'a pas encore de mot de passe. 8 à 64 caractères. La liaison n'est " +
    "pas chiffrée : choisissez un mot de passe utilisé nulle part ailleurs.",
  loginTitle: "Connexion",
  password: "Mot de passe",
  repeated: "Le même mot de passe",
  create: "Créer",
  logIn: "Se connecter",
  logOut: "Se déconnecter",
  damagedTitle: "Mot de passe illisible",
  damagedHelp:
    "Maintenez le bouton BOOT de la carte pendant 10 secondes. Cela efface le mot de " +
    "passe et les réglages réseau et arrête le programme, qui est conservé.",
  passwordShort: "Mot de passe trop court : 8 caractères au moins.",
  passwordLong:
    "Mot de passe trop long : 64 caractères au plus, moins avec des accents ou des symboles.",
  passwordCharacters: "Le mot de passe contient un caractère interdit.",
  passwordMismatch: "Les deux mots de passe sont différents.",
  passwordRefused: "La carte refuse ce mot de passe.",
  passwordExists:
    "Un mot de passe vient d'être créé. Si ce n'est pas vous, maintenez le bouton BOOT " +
    "de la carte 10 secondes, puis vérifiez le programme et le démarrage automatique.",
  logoutUnconfirmed:
    "La carte n'a pas confirmé la déconnexion : la session dure jusqu'à 30 minutes " +
    "sans utilisation.",
  createForbidden:
    "La carte est déjà réglée mais n'a pas de mot de passe : maintenez son bouton BOOT " +
    "10 secondes, puis créez-en un.",
  wrongPassword: "Mot de passe faux.",
  wait: "Trop de mots de passe faux. Attendez {seconds} s.",
  sessionEnded: "La session est terminée. Reconnectez-vous.",
  badAnswer: "La réponse de la carte est illisible.",
  forbidden: "La carte refuse cette demande.",
  running: "Arrêtez d'abord le programme.",
  boardBusy: "La carte est occupée. Réessayez.",
  writeFailed: "La carte n'a pas pu écrire dans sa mémoire.",
  failed: "L'action a échoué.",
  state: "État",
  STARTING: "Démarrage",
  STOP: "Arrêté",
  RUN: "En marche",
  FAULT: "Défaut",
  fault: "Défaut",
  program: "Programme",
  programPresent: "Chargé",
  programNone: "Aucun",
  stale: "La carte ne répond pas : l'affichage est ancien.",
  notVerified: "Le profil de cette carte n'a pas été vérifié sur la carte.",
  factoryPassword:
    "Le point d'accès a encore le mot de passe d'usine, le même sur toutes les cartes.",
  noEditor: "L'éditeur ladder n'est pas encore écrit.",
  noSafety: "Ce n'est pas un automate de sécurité.",
};

export const kLanguages = ["en", "fr"] as const;
export type Language = (typeof kLanguages)[number];
export const kTexts: Record<Language, Record<TextKey, string>> = { en, fr };

export function text(
  language: Language,
  key: TextKey,
  values: Record<string, string | number> = {},
): string {
  return kTexts[language][key].replace(/\{(\w+)\}/g, (place, name: string) =>
    String(values[name] ?? place),
  );
}

const isLanguage = (value: unknown): value is Language =>
  kLanguages.includes(value as Language);

// chosen: what the user picked before. preferred: the languages of the browser.
export function pickLanguage(chosen: string | null, preferred: readonly string[]): Language {
  if (isLanguage(chosen)) return chosen;
  return preferred.map((tag) => tag.slice(0, 2).toLowerCase()).find(isLanguage) ?? "en";
}
