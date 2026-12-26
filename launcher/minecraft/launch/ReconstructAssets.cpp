/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "ReconstructAssets.h"
#include <memory>
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/AssetsUtils.h"
#include "launch/LaunchTask.h"

using namespace Qt::StringLiterals;

void ReconstructAssets::executeTask()
{
    const auto instance = m_parent->instance();
    const std::shared_ptr<MinecraftInstance> minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);
    const auto components = minecraft_instance->getPackProfile();
    const auto profile = components->getProfile();
    const auto assets = profile->getMinecraftAssets();

    if (!AssetsUtils::reconstructAssets(assets->id,
                                        minecraft_instance->resourcesDir()))
    {
        Q_EMIT logLine(u"Failed to reconstruct Minecraft assets."_s,
                       MessageLevel::Error);
    }

    emitSucceeded();
}

#include "moc_ReconstructAssets.cpp"
