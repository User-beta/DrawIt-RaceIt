// Public half of the key that signs update.json (ECDSA P-256, X||Y). Made by tools\make-signing-key.ps1;
// the private half is kept off the repository (see docs\RELEASING.md).
#pragma once

static const char UPDATE_PUBLIC_KEY_HEX[] =
    "8385e1e4fe6b0ee6a0d76dd60fbf9f3e09ec8e44a1ffaf31ef75bd68856f1759"
    "21b47fd03b1b2a717e434b8ffe45df852794aece4aa4e030bfa71a86cc43f652";
