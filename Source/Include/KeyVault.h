#pragma once

#include <JuceHeader.h>

// Chiffre un secret (clé de profil, session) pour le garder sur cet ordinateur.
// Windows : DPAPI, lié au compte utilisateur. macOS et Linux : clé dérivée de l'identifiant de la machine et du compte.
namespace KeyVault {
bool seal(const juce::MemoryBlock& secret, const juce::String& label, juce::MemoryBlock& sealed);
bool open(const juce::MemoryBlock& sealed, const juce::String& label, juce::MemoryBlock& secret);
}  // namespace KeyVault
