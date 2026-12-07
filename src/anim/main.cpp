/*
    SPDX-License-Identifier: MPL-2.0
*/

#include "anim.h"

namespace KWin
{

KWIN_EFFECT_FACTORY_SUPPORTED(DwindleAnimEffect,
                              "metadata.json",
                              return DwindleAnimEffect::supported();)

} // namespace KWin

#include "main.moc"
