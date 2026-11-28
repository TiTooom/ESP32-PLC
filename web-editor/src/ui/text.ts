// The words of the page, in each language.
import type { ErrorCode } from "../model/project_check.ts";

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
  draftOnly: "Local draft: not sent to the board yet.",
  draftUnreadable:
    "The program kept in this browser cannot be read: a new one is shown. The former " +
    "text is kept apart.",
  draftNotKept:
    "This browser does not keep the program: it will be lost when the page closes.",
  sections: "Sections",
  sectionName: "Name of the section",
  addSection: "New section",
  removeSection: "Delete the section",
  boardPage: "Board",
  noAnswer: "No answer",
  toolContact: "Contact",
  toolContactOff: "Normally closed contact",
  toolCompare: "Comparison",
  toolBlock: "Block",
  toolCoil: "Coil",
  toolCoilOff: "Negated coil",
  toolSet: "Set",
  toolReset: "Reset",
  blockType: "Type of block",
  hintEdit: "Choose a tool; double click an element to change it.",
  hintPlace: "Click a place. Drag below several elements for one branch. Esc: give up.",
  delete: "Delete",
  undo: "Undo",
  redo: "Redo",
  pinIn: "input",
  pinOut: "output",
  operand: "Variable or address",
  negated: "Inverted",
  declare: "Create {name} ({type})",
  ok: "OK",
  left: "Left value",
  right: "Right value",
  comparison: "Comparison",
  blockName: "Name of the block",
  target: "Writes to",
  network: "Network {number}",
  comment: "Comment",
  moveUp: "Move up",
  moveDown: "Move down",
  addNetwork: "Network",
  removeNetwork: "Delete the network",
  variables: "Variables",
  addVariable: "New variable",
  name: "Name",
  type: "Type",
  address: "Address",
  initial: "Initial value",
  retain: "Retained",
  noError: "No error",
  errorTitle: "Errors: {count}",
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
  draftOnly: "Brouillon local : pas encore envoyé à la carte.",
  draftUnreadable:
    "Le programme gardé dans ce navigateur est illisible : un nouveau est affiché. " +
    "L'ancien texte est mis de côté.",
  draftNotKept:
    "Ce navigateur ne garde pas le programme : il sera perdu à la fermeture de la page.",
  sections: "Sections",
  sectionName: "Nom de la section",
  addSection: "Nouvelle section",
  removeSection: "Supprimer la section",
  boardPage: "Carte",
  noAnswer: "Pas de réponse",
  toolContact: "Contact",
  toolContactOff: "Contact inversé",
  toolCompare: "Comparaison",
  toolBlock: "Bloc",
  toolCoil: "Bobine",
  toolCoilOff: "Bobine inversée",
  toolSet: "Mise à 1",
  toolReset: "Mise à 0",
  blockType: "Type de bloc",
  hintEdit: "Choisissez un outil ; double-clic sur un élément pour le modifier.",
  hintPlace:
    "Cliquez une place. Glissez sous plusieurs éléments pour une seule branche. Échap : annuler.",
  delete: "Supprimer",
  undo: "Annuler",
  redo: "Rétablir",
  pinIn: "entrée",
  pinOut: "sortie",
  operand: "Variable ou adresse",
  negated: "Inversé",
  declare: "Créer {name} ({type})",
  ok: "OK",
  left: "Valeur de gauche",
  right: "Valeur de droite",
  comparison: "Comparaison",
  blockName: "Nom du bloc",
  target: "Écrit dans",
  network: "Réseau {number}",
  comment: "Commentaire",
  moveUp: "Monter",
  moveDown: "Descendre",
  addNetwork: "Réseau",
  removeNetwork: "Supprimer le réseau",
  variables: "Variables",
  addVariable: "Nouvelle variable",
  name: "Nom",
  type: "Type",
  address: "Adresse",
  initial: "Valeur initiale",
  retain: "Rémanente",
  noError: "Aucune erreur",
  errorTitle: "Erreurs : {count}",
  noSafety: "Ce n'est pas un automate de sécurité.",
};

const enErrors: Record<ErrorCode, string> = {
  notJson: "The text cannot be read.",
  badFormat: "Unknown version of the project.",
  badShape: "A value is missing or of the wrong form.",
  unknownKey: "Unknown key.",
  tooMany: "Too many entries.",
  tooDeep: "Too many groups one within another.",
  badName:
    "Not a name: letters, digits and _, starting with a letter or _, 47 at most.",
  duplicateName: "This name is already used.",
  badType: "Unknown type.",
  badAddress: "Not an address that this type can have.",
  duplicateAddress: "This address already has a variable.",
  badInitial: "Not a value of this type.",
  badRetain: "A point of the board cannot be retained.",
  badAccess: "Access not allowed here.",
  badLanguage: "Unknown language.",
  badElement: "Unknown element.",
  emptyBranch: "An empty branch lets the power through whatever the others say.",
  badOperand: "Missing or wrong variable, address or value.",
  unknownName: "Nothing has this name.",
  notBoolean: "A boolean is needed.",
  notWritable: "This cannot be written.",
  noSuchPoint: "The board has no such input or output.",
  notSupported: "Not supported yet.",
  unknownBlock: "The board does not have this block.",
  unknownPin: "This block has no such pin.",
  powerPin: "This pin is wired by the network itself.",
  missingPin: "This input of the block must be given.",
  typeMismatch: "The types do not match.",
  notReadable: "Only the outputs of a block can be read.",
  tooComplex: "The network is too complex for the board.",
  tooLarge: "The program is too large for the board.",
  badCatalog: "The list of blocks of the board cannot be read.",
};

const frErrors: Record<ErrorCode, string> = {
  notJson: "Le texte est illisible.",
  badFormat: "Version de projet inconnue.",
  badShape: "Une valeur manque ou a une mauvaise forme.",
  unknownKey: "Clé inconnue.",
  tooMany: "Trop d'éléments.",
  tooDeep: "Trop de groupes les uns dans les autres.",
  badName:
    "Nom impossible : lettres, chiffres et _, commençant par une lettre ou _, 47 au plus.",
  duplicateName: "Ce nom est déjà pris.",
  badType: "Type inconnu.",
  badAddress: "Adresse impossible pour ce type.",
  duplicateAddress: "Cette adresse a déjà une variable.",
  badInitial: "Ce n'est pas une valeur de ce type.",
  badRetain: "Un point de la carte ne peut pas être rémanent.",
  badAccess: "Accès interdit ici.",
  badLanguage: "Langage inconnu.",
  badElement: "Élément inconnu.",
  emptyBranch: "Une branche vide laisse passer quoi que disent les autres.",
  badOperand: "Variable, adresse ou valeur manquante ou fausse.",
  unknownName: "Rien ne porte ce nom.",
  notBoolean: "Il faut un booléen.",
  notWritable: "Cela ne peut pas être écrit.",
  noSuchPoint: "La carte n'a pas cette entrée ou sortie.",
  notSupported: "Pas encore pris en charge.",
  unknownBlock: "La carte n'a pas ce bloc.",
  unknownPin: "Ce bloc n'a pas cette broche.",
  powerPin: "Cette broche est câblée par le réseau lui-même.",
  missingPin: "Cette entrée du bloc doit être remplie.",
  typeMismatch: "Les types ne vont pas ensemble.",
  notReadable: "Seules les sorties d'un bloc se lisent.",
  tooComplex: "Le réseau est trop complexe pour la carte.",
  tooLarge: "Le programme est trop gros pour la carte.",
  badCatalog: "La liste des blocs de la carte est illisible.",
};

export const kLanguages = ["en", "fr"] as const;
export type Language = (typeof kLanguages)[number];
export const kTexts: Record<Language, Record<TextKey, string>> = { en, fr };

export const kErrorTexts: Record<Language, Record<ErrorCode, string>> = {
  en: enErrors,
  fr: frErrors,
};

export const errorText = (language: Language, code: ErrorCode) => kErrorTexts[language][code];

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
