/*
    SPDX-License-Identifier: MPL-2.0
*/

#include "tiler.h"

#include <main.h>
#include <plugin.h>

class KwindleFactory : public KWin::PluginFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginFactory_iid FILE "metadata.json")
    Q_INTERFACES(KWin::PluginFactory)

public:
    std::unique_ptr<KWin::Plugin> create() const override
    {
        return std::make_unique<Kwindle::Tiler>();
    }
};

#include "main.moc"
