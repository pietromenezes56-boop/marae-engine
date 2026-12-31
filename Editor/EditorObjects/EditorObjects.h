#pragma once

class Scene;

class EditorObjects
{
public:
    static void CreateGlobalLight(
        Scene& scene
    );

    static void CreateGlobalScript(
        Scene& scene
    );

    static void CreateDefaultObjects(
        Scene& scene
    );
};
