// N2PD_API.h - New 2 Player Deluxe: las funciones de N2PD.asi para un plugin ASI (C++). Libre para usar en tus mods.
// Guia: docs\N2PD_API_ASI_es.md (English: docs\N2PD_API_ASI_en.md). Lo que hace cada funcion, con detalle: docs\N2PD_API_CLEO_es.md.
//
//   #include "N2PD_API.h"
//   static N2PD_Api n2pd;              // una para todo tu plugin
//   n2pd.Load();                       // al empezar o al cargar una partida, no en DllMain (N2PD.asi puede cargarse despues)
//   if (n2pd.N2PD_SetScreen) { ... }   // sin N2PD, o con una version que no la tiene, la funcion queda en nullptr
//
// - Todas son __cdecl y se llaman con sus parametros en orden.
// - Jugadores: 0 el P1 (CJ), 1 el P2. Pantallas: 0 la del P1, 1 la del P2, -1 las dos.
// - "Coordenadas de la ventana": 640x448 de la ventana del juego, las de DRAW_STRING_EXT y DRAW_TEXTURE_PLUS de CLEO+.
// - Los vehiculos, peatones, objetos, blips y checkpoints van por su handle de script (CPools::GetPedRef, CPools::GetVehicleRef...).
// - "En este frame": lo que dibuja o muestra algo se pide en cada frame, en la logica (processScriptsEvent o gameProcessEvent).
// - Lo que devuelve un puntero es de N2PD: no lo cambies ni lo liberes, y copialo si lo vas a guardar.
#pragma once
#include <windows.h>

struct RwTexture; // de RenderWare (plugin-sdk ya la define)

struct N2PD_Api {
    // ---- Saber como se juega ----
    int (__cdecl* N2PD_GetVersion)() = nullptr;                            // version de la API
    int (__cdecl* N2PD_GetPlayer2)() = nullptr;                            // handle del P2 de N2PD, o -1 (sin P2 y en el modo turnos)
    int (__cdecl* N2PD_IsSplitScreen)() = nullptr;                         // 1 pantalla dividida (tambien multimonitor); 0 una pantalla
    int (__cdecl* N2PD_GetOrientation)() = nullptr;                        // 0 vertical (lado a lado), 1 horizontal (arriba y abajo)
    int (__cdecl* N2PD_IsSquareScreens)() = nullptr;                       // 1 si cada pantalla va en 4:3 con bordes negros
    int (__cdecl* N2PD_IsTurnMode)() = nullptr;                            // 1 durante el modo turnos
    int (__cdecl* N2PD_GetTurnPlayer)() = nullptr;                         // de quien es el turno, o -1
    int (__cdecl* N2PD_IsPlayerInTransition)(int player) = nullptr;        // 1 entrando o saliendo de un interior, o caido
    int (__cdecl* N2PD_CanHidePlayer2)() = nullptr;                        // 1 si nadie puede ver al P2 en este momento
    const char* (__cdecl* N2PD_GetPlayerName)(int player) = nullptr;       // su nombre, con las letras de la fuente del juego
    const int* (__cdecl* N2PD_GetPlayerColor)(int player) = nullptr;       // 3 enteros: rojo, verde y azul (0-255)
    int (__cdecl* N2PD_SettingsChanged)(int id) = nullptr;                 // 1 la primera vez despues de que el menu guardo cambios (id 8-15)
    void (__cdecl* N2PD_LogText)(const char* text) = nullptr;              // una linea en N2PD.log (con el log encendido)

    // ---- Textos en la pantalla de un jugador ----
    int (__cdecl* N2PD_SetScreen)(int screen) = nullptr;                   // pantalla de los textos del juego y de CSprite::CalcScreenCoors;
                                                                           // devuelve la anterior: devuelvela enseguida
    int (__cdecl* N2PD_GetScreen)() = nullptr;                             // la pantalla elegida
    float* (__cdecl* N2PD_GetScreenRect)(int player) = nullptr;            // 4 floats: x, y, ancho, alto en coordenadas de la ventana
    int (__cdecl* N2PD_GetHearingScreen)(float x, float y, float z, float range) = nullptr; // que pantalla oye ese punto (-2 nadie)
    int (__cdecl* N2PD_GetScannerScreen)() = nullptr;                      // pantalla del escaner de la policia que suena (-2 ninguno)

    // ---- Dibujar en la pantalla de un jugador (en este frame) ----
    RwTexture* (__cdecl* N2PD_GetTexture)(const char* name) = nullptr;     // un PNG de models, models\txd o avatars (carpeta de N2PD)
    void (__cdecl* N2PD_DrawTexture)(int screen, RwTexture* texture, float x, float y, float width, float height,
                                     int r, int g, int b, int a) = nullptr; // como DRAW_TEXTURE_PLUS, en coordenadas de la ventana
    void (__cdecl* N2PD_DrawStringExt)(int screen, const char* text, float x, float y, float scaleX, float scaleY, int fixAR,
                                       int style, int proportional, int align, float wrap, int justify, int r, int g, int b,
                                       int a, int outline, int shadow, int dropR, int dropG, int dropB, int dropA,
                                       int background, int backR, int backG, int backB, int backA) = nullptr; // como DRAW_STRING_EXT
    int (__cdecl* N2PD_LoadGameTxd)(const char* txd) = nullptr;            // models\txd\<txd>.txd en un lugar propio: su numero, o 0
    RwTexture* (__cdecl* N2PD_GetGameTexture)(int txd, const char* texture) = nullptr; // una textura de ese TXD, o nullptr
    void (__cdecl* N2PD_ReleaseGameTxd)(int txd) = nullptr;                // lo suelta al final del frame
    void (__cdecl* N2PD_DrawSprite)(int screen, RwTexture* texture, float x, float y, float width, float height,
                                    int r, int g, int b, int a) = nullptr;  // como DRAW_SPRITE, en unidades de la vista (o del lienzo)
    void (__cdecl* N2PD_DrawSpriteWithRotation)(int screen, RwTexture* texture, float x, float y, float width, float height,
                                                float angle, int r, int g, int b, int a) = nullptr; // como DRAW_SPRITE_WITH_ROTATION
    void (__cdecl* N2PD_DrawRect)(int screen, float x, float y, float width, float height,
                                  int r, int g, int b, int a) = nullptr;    // como DRAW_RECT, en unidades de la vista (o del lienzo)
    void (__cdecl* N2PD_DrawText)(int screen, const char* text, float x, float y, int font, float scaleX, float scaleY,
                                  int r, int g, int b, int a, int align, int edge) = nullptr; // como DISPLAY_TEXT
    void (__cdecl* N2PD_SetArcadeFrame)(int screen, int region) = nullptr; // un lienzo de 448 de alto en esa parte de su vista (-1 sin el)
    float* (__cdecl* N2PD_GetArcadeSize)(int screen, int region) = nullptr; // 2 floats: el ancho y el alto de ese lienzo

    // ---- Marcadores, blips, checkpoints y objetos ----
    void (__cdecl* N2PD_SetMarkerPlayer)(int player) = nullptr;            // el cilindro del siguiente LOCATE del script, de ese jugador
    void (__cdecl* N2PD_SetCheckpointScreen)(int checkpoint, int screen) = nullptr; // el marcador 3D de un checkpoint en una pantalla
    void (__cdecl* N2PD_SetBlipScreen)(int blip, int screen) = nullptr;    // un blip solo en el minimapa de una pantalla
    void (__cdecl* N2PD_SetObjectTint)(int object, int player) = nullptr;  // ese objeto con el color de ese jugador, en este frame

    // ---- Camara, mando y paneles ----
    int (__cdecl* N2PD_SetCamera)(int player) = nullptr;                   // la camara de los comandos de camara (1 la del P2); 0 sin ella
    const void* (__cdecl* N2PD_GetPlayer2Camera)() = nullptr;              // la CCamera del P2, solo para leerla; nullptr sin ella
    void* (__cdecl* N2PD_GetPlayerPad)(int player) = nullptr;              // el CPad de su mando (con el intercambio de teclado resuelto)
    unsigned int (__cdecl* N2PD_GetLastCallTime)(int player) = nullptr;    // ultima vez que el otro lo llamo (hora del juego, ms), o 0
    void (__cdecl* N2PD_ShowNowPlaying)(int player) = nullptr;             // el panel "Jugando ahora" de ese jugador, en este frame
    void (__cdecl* N2PD_ShowNowPlayingAction)(int player, int action) = nullptr; // igual, con lo que hace (1 a 5)

    // ---- Vehiculos y grupo ----
    int (__cdecl* N2PD_AttachToVehicle)(int player, int vehicle) = nullptr;           // encima del vehiculo; 1 si se hizo
    int (__cdecl* N2PD_AttachUntilDriverLeaves)(int player, int vehicle) = nullptr;   // igual, se suelta cuando el chofer se baja
    int (__cdecl* N2PD_DetachFromVehicle)(int player) = nullptr;                      // lo suelta; 1 si iba adjunto
    int (__cdecl* N2PD_GetAttachedVehicle)(int player) = nullptr;                     // el vehiculo al que va adjunto, o -1
    int (__cdecl* N2PD_GetCarCharIsEntering)(int ped) = nullptr;                      // el vehiculo en que va o al que se sube, o -1
    void (__cdecl* N2PD_PlacePlayer2BesidePlayer1)() = nullptr;                       // el P2 a un lado de CJ
    int (__cdecl* N2PD_GetPlayer2Group)() = nullptr;                                  // el grupo propio del P2, o -1

    // ---- Adaptar una mision (cambian como trata N2PD al script de la mision del juego; terminan solas con la mision) ----
    void (__cdecl* N2PD_SetCarObjectivesForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetWeaponObjectivesForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetLocatesForBoth)(int mode) = nullptr;
    void (__cdecl* N2PD_SetAreasForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetDamageForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetLocateNeedsBoth)(float x, float y) = nullptr;
    void (__cdecl* N2PD_SetPlayer1MissionVehicle)(int vehicle) = nullptr;
    void (__cdecl* N2PD_SetPlayer2MissionVehicle)(int vehicle) = nullptr;
    int (__cdecl* N2PD_GetMissionVehicle)(int player) = nullptr;
    void (__cdecl* N2PD_SetAttachedCountsAsSeated)(int ped) = nullptr;
    void (__cdecl* N2PD_SetWatchedPlayer)(int player) = nullptr;
    void (__cdecl* N2PD_SetPlayer2CopiesPlayer1)(int on) = nullptr;
    void (__cdecl* N2PD_SetAttachForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetBringOtherPlayerAtStart)(int on) = nullptr;
    void (__cdecl* N2PD_SetEnterInteriorsTogether)(int on) = nullptr;
    void (__cdecl* N2PD_SetWantedSharedForMission)(int on) = nullptr;
    void (__cdecl* N2PD_SetLeaveCarForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetSingleScreen)(int on) = nullptr;
    void (__cdecl* N2PD_SetSharescreen)(int on) = nullptr;
    void (__cdecl* N2PD_SetSplitscreen)(int on) = nullptr;
    void (__cdecl* N2PD_SetSharedCamera)(int on) = nullptr;
    void (__cdecl* N2PD_CopyMissionCameraOrders)(int on) = nullptr;
    void (__cdecl* N2PD_SetCameraOnBothPlayers)(int on) = nullptr;
    void (__cdecl* N2PD_SetMissionTextScreen)(int screen) = nullptr;
    void (__cdecl* N2PD_SetScreenCounter)(int screen, const char* gxtKey, int value) = nullptr;
    void (__cdecl* N2PD_SetRaceHud)(int screen, int position, int total, int lap, int laps, int minutes, int seconds) = nullptr;
    void (__cdecl* N2PD_SetMenuForBoth)(int on) = nullptr;
    void (__cdecl* N2PD_SetMissionButtonsToPlayer2)(int on) = nullptr;
    void (__cdecl* N2PD_SetMissionButtonForBoth)(int button) = nullptr;
    void (__cdecl* N2PD_SetShootingToPlayer2)(int on) = nullptr;
    void (__cdecl* N2PD_StartTurns)(int seconds) = nullptr;
    void (__cdecl* N2PD_EndTurns)() = nullptr;
    void (__cdecl* N2PD_StartSoloMission)() = nullptr;
    void (__cdecl* N2PD_EndSoloMission)() = nullptr;
    int (__cdecl* N2PD_AreMissionFixesOn)() = nullptr;

    // ---- Avanzado: cambiar los scripts del juego ("NOMBRE:patron|patron") ----
    int (__cdecl* N2PD_ScriptHasCode)(const char* text) = nullptr;
    int (__cdecl* N2PD_ScriptSkipCode)(const char* text) = nullptr;
    int (__cdecl* N2PD_ScriptReplaceCode)(const char* text) = nullptr;
    int (__cdecl* N2PD_ReplaceGameScript)(const char* name) = nullptr;

    // Busca las funciones en N2PD.asi. false si no esta cargado (entonces todas quedan en nullptr).
    bool Load() {
        HMODULE module = GetModuleHandleA("N2PD.asi");
        if (!module)
            return false;
#define N2PD_API_LOAD(name) name = reinterpret_cast<decltype(name)>(GetProcAddress(module, #name))
        N2PD_API_LOAD(N2PD_GetVersion);
        N2PD_API_LOAD(N2PD_GetPlayer2);
        N2PD_API_LOAD(N2PD_IsSplitScreen);
        N2PD_API_LOAD(N2PD_GetOrientation);
        N2PD_API_LOAD(N2PD_IsSquareScreens);
        N2PD_API_LOAD(N2PD_IsTurnMode);
        N2PD_API_LOAD(N2PD_GetTurnPlayer);
        N2PD_API_LOAD(N2PD_IsPlayerInTransition);
        N2PD_API_LOAD(N2PD_CanHidePlayer2);
        N2PD_API_LOAD(N2PD_GetPlayerName);
        N2PD_API_LOAD(N2PD_GetPlayerColor);
        N2PD_API_LOAD(N2PD_SettingsChanged);
        N2PD_API_LOAD(N2PD_LogText);
        N2PD_API_LOAD(N2PD_SetScreen);
        N2PD_API_LOAD(N2PD_GetScreen);
        N2PD_API_LOAD(N2PD_GetScreenRect);
        N2PD_API_LOAD(N2PD_GetHearingScreen);
        N2PD_API_LOAD(N2PD_GetScannerScreen);
        N2PD_API_LOAD(N2PD_GetTexture);
        N2PD_API_LOAD(N2PD_DrawTexture);
        N2PD_API_LOAD(N2PD_DrawStringExt);
        N2PD_API_LOAD(N2PD_LoadGameTxd);
        N2PD_API_LOAD(N2PD_GetGameTexture);
        N2PD_API_LOAD(N2PD_ReleaseGameTxd);
        N2PD_API_LOAD(N2PD_DrawSprite);
        N2PD_API_LOAD(N2PD_DrawSpriteWithRotation);
        N2PD_API_LOAD(N2PD_DrawRect);
        N2PD_API_LOAD(N2PD_DrawText);
        N2PD_API_LOAD(N2PD_SetArcadeFrame);
        N2PD_API_LOAD(N2PD_GetArcadeSize);
        N2PD_API_LOAD(N2PD_SetMarkerPlayer);
        N2PD_API_LOAD(N2PD_SetCheckpointScreen);
        N2PD_API_LOAD(N2PD_SetBlipScreen);
        N2PD_API_LOAD(N2PD_SetObjectTint);
        N2PD_API_LOAD(N2PD_SetCamera);
        N2PD_API_LOAD(N2PD_GetPlayer2Camera);
        N2PD_API_LOAD(N2PD_GetPlayerPad);
        N2PD_API_LOAD(N2PD_GetLastCallTime);
        N2PD_API_LOAD(N2PD_ShowNowPlaying);
        N2PD_API_LOAD(N2PD_ShowNowPlayingAction);
        N2PD_API_LOAD(N2PD_AttachToVehicle);
        N2PD_API_LOAD(N2PD_AttachUntilDriverLeaves);
        N2PD_API_LOAD(N2PD_DetachFromVehicle);
        N2PD_API_LOAD(N2PD_GetAttachedVehicle);
        N2PD_API_LOAD(N2PD_GetCarCharIsEntering);
        N2PD_API_LOAD(N2PD_PlacePlayer2BesidePlayer1);
        N2PD_API_LOAD(N2PD_GetPlayer2Group);
        N2PD_API_LOAD(N2PD_SetCarObjectivesForBoth);
        N2PD_API_LOAD(N2PD_SetWeaponObjectivesForBoth);
        N2PD_API_LOAD(N2PD_SetLocatesForBoth);
        N2PD_API_LOAD(N2PD_SetAreasForBoth);
        N2PD_API_LOAD(N2PD_SetDamageForBoth);
        N2PD_API_LOAD(N2PD_SetLocateNeedsBoth);
        N2PD_API_LOAD(N2PD_SetPlayer1MissionVehicle);
        N2PD_API_LOAD(N2PD_SetPlayer2MissionVehicle);
        N2PD_API_LOAD(N2PD_GetMissionVehicle);
        N2PD_API_LOAD(N2PD_SetAttachedCountsAsSeated);
        N2PD_API_LOAD(N2PD_SetWatchedPlayer);
        N2PD_API_LOAD(N2PD_SetPlayer2CopiesPlayer1);
        N2PD_API_LOAD(N2PD_SetAttachForBoth);
        N2PD_API_LOAD(N2PD_SetBringOtherPlayerAtStart);
        N2PD_API_LOAD(N2PD_SetEnterInteriorsTogether);
        N2PD_API_LOAD(N2PD_SetWantedSharedForMission);
        N2PD_API_LOAD(N2PD_SetLeaveCarForBoth);
        N2PD_API_LOAD(N2PD_SetSingleScreen);
        N2PD_API_LOAD(N2PD_SetSharescreen);
        N2PD_API_LOAD(N2PD_SetSplitscreen);
        N2PD_API_LOAD(N2PD_SetSharedCamera);
        N2PD_API_LOAD(N2PD_CopyMissionCameraOrders);
        N2PD_API_LOAD(N2PD_SetCameraOnBothPlayers);
        N2PD_API_LOAD(N2PD_SetMissionTextScreen);
        N2PD_API_LOAD(N2PD_SetScreenCounter);
        N2PD_API_LOAD(N2PD_SetRaceHud);
        N2PD_API_LOAD(N2PD_SetMenuForBoth);
        N2PD_API_LOAD(N2PD_SetMissionButtonsToPlayer2);
        N2PD_API_LOAD(N2PD_SetMissionButtonForBoth);
        N2PD_API_LOAD(N2PD_SetShootingToPlayer2);
        N2PD_API_LOAD(N2PD_StartTurns);
        N2PD_API_LOAD(N2PD_EndTurns);
        N2PD_API_LOAD(N2PD_StartSoloMission);
        N2PD_API_LOAD(N2PD_EndSoloMission);
        N2PD_API_LOAD(N2PD_AreMissionFixesOn);
        N2PD_API_LOAD(N2PD_ScriptHasCode);
        N2PD_API_LOAD(N2PD_ScriptSkipCode);
        N2PD_API_LOAD(N2PD_ScriptReplaceCode);
        N2PD_API_LOAD(N2PD_ReplaceGameScript);
#undef N2PD_API_LOAD
        return N2PD_GetVersion != nullptr;
    }
};
