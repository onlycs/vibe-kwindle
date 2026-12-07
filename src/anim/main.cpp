/*
    SPDX-License-Identifier: MPL-2.0
*/

#include "anim.h"

namespace KWin
{

KWIN_EFFECT_FACTORY_SUPPORTED(KwindleAnimEffect,
                              "metadata.json",
                              return KwindleAnimEffect::supported();)

} // namespace KWin

#include "main.moc"
