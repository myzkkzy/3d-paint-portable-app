#include "core/TextureSetCommands.h"

#include "core/Document.h"

#include <cstddef>

namespace ppa3d::core {

namespace {

TextureSet* findTextureSet(Document& document, std::size_t texture_set)
{
    return texture_set < document.textureSets().size() ? &document.textureSets().at(texture_set)
                                                       : nullptr;
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): 番号と強さの順はほかのコマンド（レイヤー・値）と同じ
SetHeightStrengthCommand::SetHeightStrengthCommand(std::size_t texture_set, float strength)
    : m_textureSet(texture_set)
    , m_strength(clampHeightStrength(strength))
{}

bool SetHeightStrengthCommand::execute(Document& document)
{
    TextureSet* set = findTextureSet(document, m_textureSet);
    if (set == nullptr) {
        return false;
    }
    m_previous = set->heightStrength;
    set->heightStrength = m_strength;
    return m_strength != m_previous;
}

void SetHeightStrengthCommand::undo(Document& document)
{
    if (TextureSet* set = findTextureSet(document, m_textureSet)) {
        set->heightStrength = m_previous;
    }
}

void SetHeightStrengthCommand::redo(Document& document)
{
    if (TextureSet* set = findTextureSet(document, m_textureSet)) {
        set->heightStrength = m_strength;
    }
}

} // namespace ppa3d::core
