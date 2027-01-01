/*
	MixSets by Junior_Djjr and entire GTA 3D Era community
*/
#include "MixSets.h"
#include "ReadIni.h"
#include "Common.h"

// Game
#include "extensions/ScriptCommands.h"
#include "CPedIntelligence.h"
#include "CWeather.h"
#include "CTheScripts.h"
#include "CTimer.h"
#include "CTimeCycle.h"
#include "CEntryExitManager.h"
#include "CGeneral.h"
#include <game_sa\common.h>
#include "CMessages.h"
#include "CGame.h"
#include "IMFX/Gunflashes.h"
#include "CAEVehicleAudioEntity.h"
#include "CAESound.h"
#include "CPools.h"
#include "CVisibilityPlugins.h"
#include "CWorld.h"
#include <cmath>
#include <algorithm>
#include <ctime>
#include <sstream>
#include <vector>
#include <unordered_set>
#include <cstring>

// Other
#include "..\injector\assembly.hpp"
#include "IniReader/IniReader.h"
#include "TestCheat.h"
#include "N2PD_API.h"

using namespace plugin;
using namespace injector;
using namespace std;

///////////////////////////////////////////////////////////////////////////////////////////////////

// New 2 Player Deluxe (N2PD.asi). In split screen the second player has a camera of his own and the game is drawn once per screen.
// The functions are looked up when a game starts (N2PD.asi can be loaded after this plugin), any of them can be null.
static N2PD_Api G_N2PD;

// Where player 2 is looking from and where he is, for the distance checks (vehicle fade, waves). Refreshed at most once per game frame, from the
// logic (never while a screen is being drawn). N2PD_GetPlayer2Camera() hands out a copy of his CCamera whose matrix pointer can lead back to the live
// TheCamera (player 1's during the logic), so his camera is read the way N2PD documents instead: it is made TheCamera for the length of the read.
// His ped is a second point that doesn't depend on the camera at all. Both are missing without N2PD, in a shared screen, in turn mode and without a second player.
struct N2PDViewers
{
	bool hasCamera = false, hasPed = false;
	CVector camera, ped;
};
static N2PDViewers G_N2PDViewers;
static unsigned int G_N2PDViewersFrame = 0xFFFFFFFFu;
static bool G_N2PDViewersSeen = false;

static const N2PDViewers& GetN2PDViewers()
{
	if (G_N2PDViewersFrame == CTimer::m_FrameCounter) return G_N2PDViewers;
	G_N2PDViewersFrame = CTimer::m_FrameCounter;
	G_N2PDViewers.hasCamera = false;
	G_N2PDViewers.hasPed = false;
	if (G_N2PD.N2PD_SetCamera && G_N2PD.N2PD_SetCamera(1))
	{
		G_N2PDViewers.camera = TheCamera.GetPosition();
		G_N2PD.N2PD_SetCamera(0);
		G_N2PDViewers.hasCamera = true;
	}
	if (G_N2PD.N2PD_GetPlayer2)
	{
		const int handle = G_N2PD.N2PD_GetPlayer2();
		CPed* ped = handle >= 0 ? CPools::GetPed(handle) : nullptr;
		if (ped)
		{
			G_N2PDViewers.ped = ped->GetPosition();
			G_N2PDViewers.hasPed = true;
		}
	}
	const bool seen = G_N2PDViewers.hasCamera || G_N2PDViewers.hasPed;
	if (seen != G_N2PDViewersSeen)
	{
		// one line each time player 2 shows up or goes away: what N2PD gave us, for the log
		G_N2PDViewersSeen = seen;
		const CVector& cam1 = TheCamera.GetPosition();
		MixSets::lg << "N2PD: player 2 " << (seen ? "found" : "gone")
			<< " (api version " << (G_N2PD.N2PD_GetVersion ? G_N2PD.N2PD_GetVersion() : -1)
			<< "), camera 1 at " << cam1.x << " " << cam1.y << " " << cam1.z;
		if (G_N2PDViewers.hasCamera) MixSets::lg << ", camera 2 at " << G_N2PDViewers.camera.x << " " << G_N2PDViewers.camera.y << " " << G_N2PDViewers.camera.z;
		if (G_N2PDViewers.hasPed) MixSets::lg << ", ped 2 at " << G_N2PDViewers.ped.x << " " << G_N2PDViewers.ped.y << " " << G_N2PDViewers.ped.z;
		MixSets::lg << "\n";
		MixSets::lg.flush();
	}
	return G_N2PDViewers;
}

// Vehicles that VehicleUpdateClumpAlpha_Smooth took out of the render lists because they are completely faded out (see VehFade_UpdateCulling)
static std::unordered_set<CVehicle*> G_VehFadeHidden;

///////////////////////////////////////////////////////////////////////////////////////////////////

class MixSets mixSets;

MixSets::MixSets()
{
	lg.open("MixSets.log", fstream::out | fstream::trunc);
	lg << "v4.3.7" << "\n";
	lg.flush();
	 

	// -- Default values
	bEnabled = false;

	Read = false;

	G_WeaponIconScaleFix = 47.0f;
	G_VehFlipDamage = 0.1f;

	forceUpdateQualityFuncs = true;
	bProcessOnceOnScripts = false;
	bProcessOnceAfterIntro = false;
	bPlayerRenderWeaponInVehicleLastFrame = false;
	bPlayerTwoRenderWeaponInVehicleLastFrame = false;
	bNoCLEO = true;
	bOnEmergencyMissionLastFrame = false;
	curQuality = -1;
	lastQuality = -1;
	G_NoEmergencyMisWanted_MaxWantedLevel = -1;
	G_Backup_WavesRadius = 48;

	numOldCfgNotFound = 0;

	zero = 0.0;

	_flt_2_4 = 2.4f;
	_flt_1_8 = 1.8f;

	secPlayerVehicle = nullptr;

	strcpy_s(G_NoMoneyZeros_Pos, "$%d");
	strcpy_s(G_NoMoneyZeros_Neg, "-$%d");

	// -- End of Default values


	if (ReadMemory<uint8_t>(0x400088, true) != 0xCA)
	{
		lg << "ERROR: Game version not supported. Download GTA SA Crack 1.0." << "\n\n";
		lg.flush();
		MessageBoxA(0, "Game version not supported. Download GTA SA Crack 1.0.", "MixSets", 0);
		return;
	}

	Events::initRwEvent += []
	{
		if (!GetModuleHandleA("CLEO.asi")) {
			lg << "ERROR: CLEO isn't installed. It's required for some MixSets features." << "\n\n";
			bNoCLEO = true;
		}
		else bNoCLEO = false;

		if (GetModuleHandleA("SAMP.dll")) {
			lg << "SAMP = true" << "\n";
			inSAMP = true;
		}
		else inSAMP = false;

		if (GetModuleHandleA("IMFX.asi")) {
			lg << "IMFX = true" << "\n";
			bIMFX = true;
		}
		else bIMFX = false;

		if (GetModuleHandleA("GunFuncs.asi")) {
			lg << "GunFuncs = true" << "\n";
			bGunFuncs = true;
		}
		else bGunFuncs = false;

		if (GetModuleHandleA("III.VC.SA.LimitAdjuster.asi")) {
			lg << "Open Limit Adjuster = true" << "\n";
			bOLA = true;
		}
		else bOLA = false;

		hVehFuncs = GetModuleHandleA("VehFuncs.asi");
		if (hVehFuncs) {
			lg << "VehFuncs = true" << "\n";
			bVehFuncs = true;
			pVehFuncs_Ext_GetDoubleWheelOffset = (VehFuncs_Ext_GetDoubleWheelOffset)GetProcAddress(hVehFuncs, "Ext_GetDoubleWheelOffset");
		}
		else {
			bVehFuncs = false;
			pVehFuncs_Ext_GetDoubleWheelOffset = NULL;
		}
		lg << "\n";

		ReadIni_BeforeFirstFrame();

		if (bEnabled) {
			if (lang == languages::PT)
				lg << "\n" << "Terminado de ler o ini na inicialização do jogo" << "\n\n";
			else
				lg << "\n" << "Done read ini on game init" << "\n\n";
		}

		lg.flush();

		Read = true;
	};

	Events::initScriptsEvent += []
	{
		bProcessOnceOnScripts = true;
		bProcessOnceAfterIntro = true;
		G_N2PD.Load();
		G_N2PDViewersFrame = 0xFFFFFFFFu;
		G_VehFadeHidden.clear(); // a new game or a loaded one: the vehicles are new
	};


	Events::processScriptsEvent.before += [] // Note: gameProcessEvent doesn't work on SAMP
	{
		if (bEnabled)
		{
			if (Read)
			{
				ReadIni();

				if (lang == languages::PT)
					lg << "\n" << "Terminado de ler o ini no primeiro frame." << "\n\n";
				else
					lg << "\n" << "Done read ini on first frame" << "\n\n";
				lg.flush();

				Read = false;
			}

			if (G_LogAudioStats) LogAudioStats();
			if (G_FixStaleVehSounds) FixStaleVehicleSounds(); // after LogAudioStats, so the log shows what was stale before it gets cleared

			// FixMouseSensibility: the vertical sensitivity is derived from the horizontal one, which is the one the menu slider changes and the game
			// saves. It used to be derived once, when the ini was read, so a change made in the menu only reached the horizontal axis (and the aiming
			// cameras, which use the vertical value) after a restart.
			if (G_FixMouseSensibility) CCamera::m_fMouseAccelVertical = CCamera::m_fMouseAccelHorzntal * (0.0015f / 0.0025f);

			//////////////////////////////////////////////

			CPed* playerPed = FindPlayerPed(-1); // focused

			if (G_BrakeReverseFix) {
				int controlsMode = 1;
				Command<COMMAND_GET_CONTROLLER_MODE>(&controlsMode);
				if (controlsMode == 1) {
					BrakeReverseFix_Pad1Brake = 0x00B73492; // iv controls
				}
				else {
					BrakeReverseFix_Pad1Brake = 0x00B734A4; // vanilla
				}
			}

			if (G_HideWeaponsOnVehicle)
			{
				int playerId = 0;
				while (playerId <= 1)
				{
					CPed* player = FindPlayerPed(playerId);

					if (player)
					{
						if (player->bInVehicle)
						{
							bPlayerRenderWeaponInVehicleLastFrame = true;
							int camMode = TheCamera.m_aCams[0].m_nMode;
							CPad* pad = CPad::GetPad(playerId);
							if (pad->GetLookLeft() || pad->GetLookRight() ||
								(player->m_pVehicle->GetVehicleAppearance() == eVehicleApperance::VEHICLE_APPEARANCE_BIKE && pad->GetCarGunFired()) ||
								camMode == eCamMode::MODE_AIMWEAPON_FROMCAR || camMode == eCamMode::MODE_TWOPLAYER_IN_CAR_AND_SHOOTING)
							{
								player->m_pPlayerData->m_bRenderWeapon = true;
							}
							else
							{
								player->m_pPlayerData->m_bRenderWeapon = false;
							}
						}
						else
						{
							if (bPlayerRenderWeaponInVehicleLastFrame)
							{
								player->m_pPlayerData->m_bRenderWeapon = true;
								bPlayerRenderWeaponInVehicleLastFrame = false;
							}
						}
					}
					playerId++;
				}
			}

			if (G_SmoothAimIK)
			{
				// the movement is weird when starting to aim while running
				// not the best solution, but anyway
				if (playerPed->m_nMoveState <= 4)
				{
					injector::WriteMemory<float>(0x8D2E70, 0.17f, false);
				}
				else
				{
					injector::WriteMemory<float>(0x8D2E70, 0.3f, false);
				}
			}

			if (G_Fix2DGunflash) Gunflashes::ProcessPerFrame();

			if (G_FreezeWeather >= 0 && !inSAMP)
				CWeather::ForceWeatherNow(G_FreezeWeather);

			if (G_ProcessPriority > 0)
				ProcessPriority();

			curQuality = g_fx.GetFxQuality();

			if (curQuality != lastQuality || forceUpdateQualityFuncs)
			{
				forceUpdateQualityFuncs = false;

				if (G_NoStencilShadows)
					ProcessNoStencilShadows();

				if (G_UseHighPedShadows > -1)
					ProcessUseHighPedShadows();
			}

			lastQuality = curQuality;

			//////////////////////////////////////////////


			if (G_OpenedHouses && !inSAMP)
			{
				if (!CEntryExitManager::ms_bBurglaryHousesEnabled)
				{
					CEntryExitManager::EnableBurglaryHouses(true);
				}
			}

			if (G_StreamMemory > 0)
			{
				WriteMemory<uint32_t>(0x8A5A80, G_StreamMemory, false);
			}

			if (G_HowManyMinsInDay > 0 && !inSAMP)
			{
				WriteMemory<uint32_t>(0xB7015C, G_HowManyMinsInDay, false);
			}

			if (G_NoWavesIfCamHeight > 0)
			{
				if (CGame::currArea == 0 && G_NoWavesIfCamHeight >= 0.0f)
				{
					// the waves are one setting for the whole game: with two cameras (N2PD split screen) they go away only when both are high
					float camHeight = TheCamera.GetPosition().z;
					const N2PDViewers& viewers = GetN2PDViewers();
					if (viewers.hasCamera && viewers.camera.z < camHeight) camHeight = viewers.camera.z;
					if (camHeight > G_NoWavesIfCamHeight)
					{
						if (*(int*)(0x8D37D0) != 0)
						{
							G_Backup_WavesRadius = *(int*)(0x8D37D0);
							*(int*)(0x8D37D0) = 0;
						}
					}
					else
					{
						if (*(int*)(0x8D37D0) == 0)
						{
							*(int*)(0x8D37D0) = G_Backup_WavesRadius;
						}
					}
				}
			}

			if (G_BoatFoamLightingFix >= 0.0)
			{
				float balance = (CTimeCycle::m_CurrentColours.m_fWaterBlue + CTimeCycle::m_CurrentColours.m_fWaterGreen + CTimeCycle::m_CurrentColours.m_fWaterRed + CTimeCycle::m_CurrentColours.m_fWaterAlpha) / 255.0f / 4.0f;
				balance = powf(balance, 2) + 0.1f;
				balance *= G_BoatFoamLightingFix;
				if (balance > 1.0f) balance = 1.0f;

				// center
				*(float*)0x8D390C = 0.4f * balance;
				*(float*)0x8D391C = 0.4f * balance;

				// sides
				*(float*)0x8D3910 = 1.0f * balance;
				*(float*)0x8D3918 = 1.0f * balance;
			}

			if (G_NoMinimapOnInteriors)
			{
				if (!bDrawRadarHooked)
				{
					if (ReadMemory<uint8_t>(0x58FC53, true) == 0xE8) // is call
					{
						ORIGINAL_DrawRadar = ReadMemory<uintptr_t>(0x58FC53 + 1, true);
						ORIGINAL_DrawRadar += (GetGlobalAddress(0x58FC53) + 5);
						injector::MakeInline<0x58FC53, 0x58FC53 + 5>([](injector::reg_pack& regs)
						{
							if (FindPlayerPed(-1)->m_nAreaCode == 0 || CTheScripts::IsPlayerOnAMission()) {
								((void(__cdecl*)())MixSets::ORIGINAL_DrawRadar)();
							}
						});
						bDrawRadarHooked = true;
					}
				}
			}

			if (!inSAMP && !bNoCLEO)
			{
				if (G_ParaLandingFix)
				{
					unsigned int script;
					Command<GET_SCRIPT_STRUCT_NAMED>("PLCHUTE", &script);
					if (script)
					{
						unsigned char* offset = reinterpret_cast<CRunningScript*>(script)->m_pBaseIP;
						offset += 4948;

						uint32_t test = ReadMemory<uint32_t>(offset + 6);
						if (test == 0x4C4C4146) // default value: not yet fixed; valid script
						{
							/*
								0812: AS_actor - 1 perform_animation "PARA_LAND" IFP "PARACHUTE" framedelta 10.0 loopA 0 lockX 1 lockY 1 lockF 0 time - 2
								12 08 04 FF 0E 09 50 41 52 41 5F 4C 41 4E 44 0E 09 50 41 52 41 43 48 55 54 45 06 00 00 20 41 04 00 04 01 04 01 04 00 04 FE
							*/
							const uint8_t playanim[] = { 0x12, 0x08, 0x04, 0xFF, 0x0E, 0x09, 0x50, 0x41, 0x52, 0x41, 0x5F, 0x4C, 0x41, 0x4E, 0x44, 0x0E, 0x09, 0x50, 0x41, 0x52, 0x41, 0x43, 0x48, 0x55, 0x54, 0x45, 0x06, 0x00, 0x00, 0x20, 0x41, 0x04, 0x00, 0x04, 0x01, 0x04, 0x01, 0x04, 0x00, 0x04, 0xFE };
							memcpy(offset, &playanim, sizeof(playanim));
							offset += sizeof(playanim);

							const uint8_t jump[] = { 0x02, 0x00, 0x01, 0x62, 0xEC, 0xFF, 0xFF }; // 0002: goto -5022
							memcpy(offset, &jump, sizeof(jump));
						}
					}
				}

				if (G_LureRancher)
				{
					unsigned int script;
					Command<GET_SCRIPT_STRUCT_NAMED>("DRIV6", &script);
					if (script)
					{
						unsigned char* offset = reinterpret_cast<CRunningScript*>(script)->m_pBaseIP;
						offset += 4445;

						uint32_t test = ReadMemory<uint16_t>(offset);
						uint32_t test2 = ReadMemory<uint16_t>(offset + 9);
						if (test == 489 && test2 == 489) // default value: not yet fixed; valid script
						{
							WriteMemory<uint16_t>(offset, 505, false);
							offset += 9;
							WriteMemory<uint16_t>(offset, 505, false);
							offset += 47;
							WriteMemory<uint16_t>(offset, 505, false);
							offset += 8385;
							WriteMemory<uint16_t>(offset, 505, false);
						}
					}
				}

				// Both CARMOD patches use the same script: look it up once
				unsigned int carmodScript = 0;
				if (G_NoGarageRadioChange || G_TuningChoose2colors)
					Command<GET_SCRIPT_STRUCT_NAMED>("CARMOD", &carmodScript);

				if (G_NoGarageRadioChange)
				{
					unsigned int script = carmodScript;
					if (script)
					{
						unsigned char* offset = reinterpret_cast<CRunningScript*>(script)->m_pBaseIP;
						offset += 1839;

						uint16_t test = ReadMemory<uint16_t>(offset);
						if (test == 0x0A26) // default value: not yet fixed; valid script
						{
							WriteMemory<uint16_t>(offset, 0x0000, false);
							offset += 905;
							WriteMemory<uint16_t>(offset, 0x0000, false);
							offset += 688;
							WriteMemory<uint16_t>(offset, 0x0000, false);
						}
					}
				}

				if (G_NoEmergencyMisWanted)
				{
					unsigned int script[3];
					Command<GET_SCRIPT_STRUCT_NAMED>("COPCAR", &script[0]);
					Command<GET_SCRIPT_STRUCT_NAMED>("AMBULAN", &script[1]);
					Command<GET_SCRIPT_STRUCT_NAMED>("FIRETRU", &script[2]);
					if (script[0] || script[1] || script[2])
					{
						if (FindPlayerPed()->GetWantedLevel() == 0)
						{
							if (G_NoEmergencyMisWanted_MaxWantedLevel == -1)
							{
								G_NoEmergencyMisWanted_MaxWantedLevel = CWanted::MaximumWantedLevel;
							}
							CWanted::SetMaximumWantedLevel(0);
						}
						else
						{
							if (bOnEmergencyMissionLastFrame) FindPlayerPed()->SetWantedLevel(0);
						}
						if (!bOnEmergencyMissionLastFrame)
						{
							WriteMemory<uint8_t>(0x5A07D0, 0xC3, true);
						}
						bOnEmergencyMissionLastFrame = true;
					}
					else
					{
						if (bOnEmergencyMissionLastFrame && !G_NoSamSite)
						{
							WriteMemory<uint8_t>(0x5A07D0, 0x83, true);
						}
						bOnEmergencyMissionLastFrame = false;
						if (G_NoEmergencyMisWanted_MaxWantedLevel != -1)
						{
							CWanted::SetMaximumWantedLevel(G_NoEmergencyMisWanted_MaxWantedLevel);
							G_NoEmergencyMisWanted_MaxWantedLevel = -1;
						}
					}
				}

				if (G_SCMfixes)
				{
					unsigned int script;
					Command<GET_SCRIPT_STRUCT_NAMED>("DRUGS4", &script);
					if (script)
					{
						unsigned char* offset = reinterpret_cast<CRunningScript*>(script)->m_pBaseIP;
						offset += 66597;

						// Reenable some subtitles
						uint32_t test = ReadMemory<uint32_t>(offset);
						if (test == 1174995925) // default value: not yet fixed; valid script
						{
							const uint8_t NOP5bytes[] = { 0x52, 0x07, 0x03, 0x00, 0x00 };
							memcpy(offset, &NOP5bytes, sizeof(NOP5bytes));
							offset += sizeof(NOP5bytes);

							memset(offset, 0, 72);
						}
					}
				}

				if (G_TuningChoose2colors)
				{
					if (carmodScript)
					{
						*(CTheScripts::ScriptSpace + (10443 * 4)) = 2;
					}
				}
			}

			if (bProcessOnceOnScripts)
			{
				bProcessOnceOnScripts = false;
				ShowModMessages();
				if (G_FPSlimit > 0)
				{
					WriteMemory<uint8_t>(0xC1704C, G_FPSlimit, false);
				}
				if (G_EnableCensorship)
				{
					WriteMemory<uint8_t>(0xB9B7EC, false, true);
					WriteMemory<uint8_t>(0x56D188, false, true);
					WriteMemory<uint8_t>(0x56D231, false, true);
					WriteMemory<uint8_t>(0x56D271, false, true);
				}
			}
		}
		 
		if (bProcessOnceAfterIntro && *(CTheScripts::ScriptSpace + (24 * 4)) == 1 /* intro passed */)
		{
			bProcessOnceAfterIntro = false;
			ShowModMessages(); // second time, just to make sure
			if (bEnabled)
			{
				if (G_NoTutorials)
				{
					Command<Commands::TERMINATE_ALL_SCRIPTS_WITH_THIS_NAME>("HELP");
					Command<Commands::REMOVE_PICKUP>((CTheScripts::ScriptSpace + (669 * 4))); //Pickup_Info_Hospital
					Command<Commands::REMOVE_PICKUP>((CTheScripts::ScriptSpace + (670 * 4))); //Pickup_Info_Hospital_2
					Command<Commands::REMOVE_PICKUP>((CTheScripts::ScriptSpace + (671 * 4))); //Pickup_Info_Police
					*(int*)(CTheScripts::ScriptSpace + (119 * 4)) = true; //Help_Wasted_Shown
					*(int*)(CTheScripts::ScriptSpace + (126 * 4)) = true; //Help_Busted_Shown
				}
				if (G_NoStuntReward)
				{
					Command<Commands::TERMINATE_ALL_SCRIPTS_WITH_THIS_NAME>("HJ");
				}
			}
		}

		if (G_ReloadCommand.length() > 0)
		{
			if (TestCheat(&G_ReloadCommand[0]))
			{
				if (lang == languages::PT)
				{
					lg << "Recarregando..." << "\n\n";
					CMessages::AddMessageJumpQ("'MixSets.ini' recarregando.", 1000, false, false);
				}
				else
				{
					lg << "Reloading..." << "\n\n";
					CMessages::AddMessageJumpQ("'MixSets.ini' reloading.", 1000, false, false);
				}
				lg.flush();

				bReloading = true;

				G_N2PD.Load();
				G_N2PDViewersFrame = 0xFFFFFFFFu;
				MixSets::ReadIni_BeforeFirstFrame();
				MixSets::ReadIni();
				bProcessOnceAfterIntro = true;
				bProcessOnceOnScripts = true;

				bReloading = false;
			}
		}
	};

	Events::vehicleRenderEvent += [](CVehicle* vehicle) {

		if (bEnabled)
		{
			CAutomobile* automobile = (CAutomobile*)vehicle;

			if (G_TaxiLights)
			{
				if (vehicle->m_nModelIndex == MODEL_TAXI || vehicle->m_nModelIndex == MODEL_CABBIE)
				{
					if (vehicle->m_pDriver && vehicle->m_nNumPassengers == 0 && vehicle->bEngineOn && vehicle->m_fHealth > 0.0f)
					{
						automobile->SetTaxiLight(true);
					}
					else
					{
						automobile->SetTaxiLight(false);
					}
				}
			}
		}

	};

	Events::onPauseAllSounds += []
	{
		lg.flush();
		if (G_ProcessPriority > 0)
			SetIdlePriority();
	};

	Events::onResumeAllSounds += []
	{
		if (G_ProcessPriority > 0)
			ProcessPriority();
	};

}


///////////////////////////////////////////////////////////////////////////////////////////////////


void MixSets::ShowModMessages()
{
	if (MixSets::bIniFailed)
	{
		CMessages::AddMessageJumpQ("~r~ERROR: MixSets.ini not found - MixSets.ini nao encontrado", 6000, false, false);
	}
	else
	{
		if (MixSets::bVersionFailed)
		{
			if (MixSets::lang == languages::PT)
				CMessages::AddMessageJumpQ("~r~MixSets: O executavel do seu jogo nao e compativel. Use Crack 1.0 US Hoodlum ou Compact.", 10000, false, false);
			else
				CMessages::AddMessageJumpQ("~r~MixSets: Your game executable isn't compatible. Use Crack 1.0 US Hoodlum or Compact.", 10000, false, false);
		}
		else
		{
			if (MixSets::bOutdatedDesiredLoadedVeh)
			{
				if (MixSets::lang == languages::PT)
					CMessages::AddMessageJumpQ("~r~MixSets: 'DesiredLoadedVeh' (12) no arquivo MixSets.ini mudou para 'NumDesiredLoadedVeh' (22). Edite-o.", 15000, false, false);
				else
					CMessages::AddMessageJumpQ("~r~MixSets: 'DesiredLoadedVeh' (12) in the MixSets.ini file changed to 'NumDesiredLoadedVeh' (22). Edit it.", 15000, false, false);
			}
			if (MixSets::bReadOldINI)
			{
				if (MixSets::bErrorRename)
				{
					if (MixSets::lang == languages::PT)
						CMessages::AddMessageJumpQ("~r~As configuracoes do 'MixSets old.ini' foram movidas, mas houve um erro ao renomea-lo. Leia o 'MixSets.log'.", 12000, false, false);
					else
						CMessages::AddMessageJumpQ("~r~The 'MixSets old.ini' settings was moved, but there is an error when renaming it. Read the 'MixSets.log'.", 12000, false, false);
				}
				else
				{
					if (MixSets::numOldCfgNotFound > 0)
					{
						if (MixSets::numOldCfgNotFound > 1)
						{
							if (MixSets::lang == languages::PT)
								CMessages::AddMessageJumpQWithNumber("~y~As configuracoes do 'MixSets old.ini' foram movidas. Ha ~1~ avisos, leia o 'MixSets.log'.", 10000, false, MixSets::numOldCfgNotFound, 0, 0, 0, 0, 0, false);
							else
								CMessages::AddMessageJumpQWithNumber("~y~The 'MixSets old.ini' settings was moved. There is ~1~ warnings, read the 'MixSets.log'.", 10000, false, MixSets::numOldCfgNotFound, 0, 0, 0, 0, 0, false);
						}
						else
						{
							if (MixSets::lang == languages::PT)
								CMessages::AddMessageJumpQWithNumber("~y~As configuracoes do 'MixSets old.ini' foram movidas. Ha ~1~ aviso, leia o 'MixSets.log'.", 10000, false, MixSets::numOldCfgNotFound, 0, 0, 0, 0, 0, false);
							else
								CMessages::AddMessageJumpQWithNumber("~y~The 'MixSets old.ini' settings was moved. There is ~1~ warning, read the 'MixSets.log'.", 10000, false, MixSets::numOldCfgNotFound, 0, 0, 0, 0, 0, false);
						}
					}
					else
					{
						if (MixSets::lang == languages::PT)
							CMessages::AddMessageJumpQ("~y~As configuracoes do 'MixSets old.ini' foram movidas com sucesso.", 6000, false, false);
						else
							CMessages::AddMessageJumpQ("~y~As configuracoes do 'MixSets old.ini' foram movidas com sucesso.", 6000, false, false);
					}
				}
			}
		}
	}
}

void MixSets::ProcessUseHighPedShadows()
{
	if (MixSets::G_UseHighPedShadows == 0)
	{
		WriteMemory<uint8_t>(0x5E6763 + 2, 99, false);
		WriteMemory<uint8_t>(0x706BC9 + 2, 99, false);
		WriteMemory<uint8_t>(0x5E6772 + 2, 99, false);
		if (MixSets::G_NoStencilShadows || MixSets::curQuality < 1)
		{
			WriteMemory<uint8_t>(0x5E682A + 1, 1, false);
			WriteMemory<uint8_t>(0x5E6852 + 1, 1, false);
		}
	}
	else
	{
		if (MixSets::G_UseHighPedShadows == 1) {
			WriteMemory<uint8_t>(0x5E6763 + 2, MixSets::curQuality, false);
			WriteMemory<uint8_t>(0x706BC9 + 2, MixSets::curQuality, false);
			WriteMemory<uint8_t>(0x5E6772 + 2, MixSets::curQuality, false);
			if (MixSets::G_NoStencilShadows || MixSets::curQuality < 1)
			{
				WriteMemory<uint8_t>(0x5E682A + 1, 0, false);
				WriteMemory<uint8_t>(0x5E6852 + 1, 0, false);
			}
		}
	}
}

void MixSets::ProcessNoStencilShadows()
{
	if (MixSets::curQuality < 1)
	{
		WriteMemory<uint8_t>(0x70BDAC, 0x85, false);
	}
	else
	{
		WriteMemory<uint8_t>(0x70BDAC, 0x84, false);
	}
}

void MixSets::ProcessPriority()
{
	HANDLE processHandle = GetCurrentProcess();
	int priority = 0;
	switch (MixSets::G_ProcessPriority)
	{
	case 1:
		priority = IDLE_PRIORITY_CLASS;
		break;
	case 2:
		priority = BELOW_NORMAL_PRIORITY_CLASS;
		break;
	case 3:
		priority = NORMAL_PRIORITY_CLASS;
		break;
	case 4:
		priority = ABOVE_NORMAL_PRIORITY_CLASS;
		break;
	case 5:
		priority = HIGH_PRIORITY_CLASS;
		break;
	case 6:
		priority = REALTIME_PRIORITY_CLASS;
		break;
	default:
		priority = NORMAL_PRIORITY_CLASS;
		break;
	}
	SetPriorityClass(processHandle, priority);
}

void MixSets::SetIdlePriority()
{
	HANDLE processHandle = GetCurrentProcess();
	SetPriorityClass(processHandle, IDLE_PRIORITY_CLASS);
}


///////////////////////////////////////////////////////////////////////////////////////////////////

void MixSets::ReadOldINI(CIniReader& ini, fstream* lg, const string& section, const string& key)
{
	linb::bParsePreserveComments = true;

	CIniReader iniold("MixSets old.ini");
	string oldIniLine = iniold.ReadString(section, key, "");

	if (oldIniLine.length() <= 0)
	{
		if (MixSets::lang == languages::PT)
			*lg << "Aviso: " << section << ": " << key << " não encontrado no 'MixSets old.ini'. Se não é função nova, então o nome foi alterado na nova versão. Verifique.\n";
		else
			*lg << "Warning: " << section << ": " << key << " not found in 'MixSets old.ini'. If isn't new feature, then the name has changed in new version. Check it.\n";

		linb::bParsePreserveComments = false;

		MixSets::numOldCfgNotFound++;
		return;
	}

	CIniReader ininew("MixSets.ini");

	string newIniLine = ininew.ReadString(section, key, "");

	linb::bParsePreserveComments = false;

	int newIniLineLen = newIniLine.find_first_of(" #");
	int oldIniLineLen = oldIniLine.find_first_of(" #");

	newIniLine.replace(0, newIniLineLen, oldIniLine, 0, oldIniLineLen);

	int charsRemoved = (oldIniLineLen - newIniLineLen);

	if (charsRemoved < 0)
	{
		while (charsRemoved < 0)
		{
			newIniLine.insert(oldIniLineLen, " ");
			charsRemoved++;
		}
	}
	else
	{
		while (charsRemoved > 0)
		{
			if (&newIniLine[oldIniLineLen] == "#") break;
			newIniLine.replace(oldIniLineLen, 1, "");
			charsRemoved--;
		}
	}

	newIniLine.insert(0, " ");

	ininew.WriteString(section, key, newIniLine, false);
}

inline bool MixSets::FileExists(const std::string& name)
{
	struct stat buffer;
	return (stat(name.c_str(), &buffer) == 0);
}

///////////////////////////////////////////////////////////////////////////////////////////////////

bool MixSets::ReadIniFloat(CIniReader& ini, fstream* lg, const string& section, const string& key, float* f)
{
	if (MixSets::bReadOldINI) ReadOldINI(ini, lg, section, key);
	*f = ini.ReadFloat(section, key, -1);
	if (*f != -1)
	{
		*lg << section << ": " << key << " = " << fixed << *f << "\n";
		return true;
	}
	else return false;
}

bool MixSets::ReadIniInt(CIniReader& ini, fstream* lg, const string& section, const string& key, int* i)
{
	if (MixSets::bReadOldINI) ReadOldINI(ini, lg, section, key);
	*i = ini.ReadInteger(section, key, -1);
	if (*i != -1)
	{
		*lg << section << ": " << key << " = " << *i << "\n";
		return true;
	}
	else return false;
}

bool MixSets::ReadIniBool(CIniReader& ini, fstream* lg, const string& section, const string& key)
{
	if (MixSets::bReadOldINI) ReadOldINI(ini, lg, section, key);
	//bool b = ini.ReadBoolean(section, key, 0);
	bool b = ini.ReadInteger(section, key, 0) == 1;
	if (b == true)
	{
		*lg << section << ": " << key << " = true \n";
		return true;
	}
	else return false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////

bool MixSets::IncreaseMemoryValueIfValid(uintptr_t address, int32_t value, uint8_t validation, bool vp)
{
	if (ReadMemory<uint8_t>(address - 1, vp) != validation) return false;
	if (ReadMemory<int32_t>(address, vp) < value) WriteMemory<int32_t>(address, value, vp);
	return true;
}
bool MixSets::IncreaseMemoryValueIfValid_Byte(uintptr_t address, int32_t value, uint8_t validation, bool vp)
{
	if (ReadMemory<uint8_t>(address - 1, vp) != validation) return false;
	// The target is the imm8 of a 'push imm8' (sign-extended), so 127 is the highest value it can hold.
	// Previously 'value' was an int8_t, so e.g. 43 * 3 = 129 wrapped to -127 and the pool was silently left untouched.
	if (value > 127) {
		lg << "WARNING: value " << value << " does not fit in a byte; clamped to 127 (address 0x" << std::hex << address << std::dec << ")\n";
		value = 127;
	}
	if (ReadMemory<int8_t>(address, vp) < value) WriteMemory<int8_t>(address, (int8_t)value, vp);
	return true;
}

// ---- Vehicle fade inside the high-detail range ------------------------------------------------------------------------------------
// The game applies a vehicle's clump alpha (the fade-in when traffic spawns, the fade-out when it despawns) in only one place:
// RenderVehicleReallyLowDetailCB, the callback of the low-detail "_vlo" model used beyond VehLodDist. The callbacks of the high-detail
// model ignore it, so with a VehLodDist above the distance where traffic spawns, new cars just pop in.
//
// Fading the high-detail model needs more than an alpha value per part. Drawn part by part with blending, the interior, the engine and
// everything else inside the car show through the body, and turn solid all at once when the fade ends. And a part whose vertices carry their
// own colour (prelit) ignores the alpha of its material, so it would not fade at all and the faded body would show it. So a fading vehicle is
// drawn in two passes (the game draws vehicles late in the frame, sorted, so the world behind them is already on the screen):
//  1. depth only: the vehicle with its driver and passengers is drawn with the colour writes off, and so are the see-through parts the game draws
//     last (its alpha list), but only where they are solid: with a high alpha test reference the glass of the windows doesn't write depth, so the
//     interior stays visible through it. What is left in the depth buffer is the surface nearest to the camera, whatever part it belongs to.
//  2. colour: the same things are drawn again and every part is blended with the vehicle alpha as the blend factor (D3DBLEND_BLENDFACTOR), whatever
//     alpha its own material or vertices have. Only the nearest surface passes the depth test, so exactly one layer is blended onto the screen: it
//     looks like the solid car, fading, with nothing inside showing. The windows and other see-through parts are drawn last, with the alpha of their
//     materials scaled by the vehicle alpha, so they keep their own transparency.
// The alpha is scaled on the materials of every atomic of the clump (body, doors, wheels, lights, anything), whichever callback draws them, and
// put back right after. On a graphics device without blend factor support, pass 2 blends with the scaled alpha of the materials alone.
// Cars, bikes, quads, trailers, boats, helicopters and planes (the vehicles whose alpha CVehicle::UpdateClumpAlpha drives) are drawn this way
// ([Densities] VehFadeCarsOnly = 1 leaves the boats, helicopters and planes out); everything else is untouched.
static const int kVehFadeMaxMaterials = 512, kVehFadeMaxGeometries = 192;
static RpMaterial* G_VehFadeMat[kVehFadeMaxMaterials];
static uint8_t G_VehFadeMatAlpha[kVehFadeMaxMaterials];
static int G_VehFadeMatCount;
static RpGeometry* G_VehFadeGeo[kVehFadeMaxGeometries];
static uint32_t G_VehFadeGeoFlags[kVehFadeMaxGeometries];
static int G_VehFadeGeoCount;

// The alpha (0-254) of a vehicle that is drawn in two passes, or -1 for everything that is drawn the usual way
// ---- Draw distance of helicopters and planes ([Densities] AirVehDrawDist) ----------------------------------------------------------------
// VehDrawDist is the 150 in 2 * (GenerationDistMultiplier * 150)^2, the squared distance beyond which the game stops drawing vehicles
// (CVisibilityPlugins::ms_vehicleLod1Dist, 0xC8803C, only read by VehicleVisibilityCB). The same value is ms_bigVehicleLod0Dist (0xC88038), the
// distance up to which planes (and the rotors of helicopters) use their detailed model. AirVehDrawDist gives helicopters and planes a draw distance of
// their own, in the same unit as VehDrawDist: VehicleVisibilityCB is replaced by a version that uses it for them, and while a helicopter or a plane is
// drawn, ms_bigVehicleLod0Dist holds it too, so they stay detailed up to the distance where they are cut. Everything else keeps VehDrawDist.
static float AirVehLod1Dist()
{
	const float distance = *(float*)0xB6F11C * MixSets::G_AirVehDrawDist; // TheCamera.m_fGenerationDistMultiplier
	return 2.0f * distance * distance;
}

static bool VehFade_IsAirClass(eVehicleType type)
{
	return type == VEHICLE_HELI || type == VEHICLE_PLANE;
}

// The squared distance beyond which this vehicle is not drawn: what VehicleVisibilityCB uses for it (and where its distance fade ends)
static float VehFade_CullDistSq(const CVehicle* veh)
{
	if (MixSets::G_AirVehDrawDist > 0.0f && VehFade_IsAirClass(veh->m_nVehicleClass)) return AirVehLod1Dist();
	return CVisibilityPlugins::ms_vehicleLod1Dist;
}

static int VehFade_FadeAlpha(CEntity* entity)
{
	if (!MixSets::G_VehFadeHiDetail) return -1; // the render hooks are also installed for AirVehDrawDist alone
	if (entity->m_nType != ENTITY_TYPE_VEHICLE) return -1;
	CVehicle* veh = (CVehicle*)entity;
	switch (veh->m_nVehicleClass)
	{
	case VEHICLE_AUTOMOBILE: case VEHICLE_MTRUCK: case VEHICLE_QUAD: case VEHICLE_BIKE: case VEHICLE_BMX: case VEHICLE_TRAILER:
		break;
	case VEHICLE_BOAT: case VEHICLE_HELI: case VEHICLE_PLANE:
		if (MixSets::G_VehFadeCarsOnly) return -1;
		break;
	default:
		return -1; // trains (the game never fades them), the fake planes and helicopters in the sky
	}
	RpClump* clump = veh->m_pRwClump;
	if (!clump) return -1;
	const int alpha = CVisibilityPlugins::GetClumpAlpha(clump);
	if (alpha >= 255) return -1;
	return alpha < 0 ? 0 : alpha;
}

static RpAtomic* VehFade_ScaleAtomicAlphaCB(RpAtomic* atomic, void* data)
{
	const int alpha = (int)(intptr_t)data;
	RpGeometry* geometry = RpAtomicGetGeometry(atomic);
	if (!geometry) return atomic;
	for (int i = 0; i < G_VehFadeGeoCount; i++)
		if (G_VehFadeGeo[i] == geometry) return atomic; // shared with an atomic that is already done (the cloned wheels, peds of the same model)
	if (G_VehFadeGeoCount >= kVehFadeMaxGeometries) return atomic;

	const uint32_t flags = (uint32_t)RpGeometryGetFlags(geometry);
	G_VehFadeGeo[G_VehFadeGeoCount] = geometry;
	G_VehFadeGeoFlags[G_VehFadeGeoCount] = flags;
	G_VehFadeGeoCount++;
	RpGeometrySetFlags(geometry, flags | rpGEOMETRYMODULATEMATERIALCOLOR); // same as the game's RenderAtomicWithAlpha: the material colour (alpha) is used

	const int numMaterials = RpGeometryGetNumMaterials(geometry);
	for (int i = 0; i < numMaterials; i++)
	{
		RpMaterial* material = RpGeometryGetMaterial(geometry, i);
		if (!material) continue;
		bool known = false;
		for (int j = 0; j < G_VehFadeMatCount; j++)
			if (G_VehFadeMat[j] == material) { known = true; break; }
		if (known || G_VehFadeMatCount >= kVehFadeMaxMaterials) continue;
		G_VehFadeMat[G_VehFadeMatCount] = material;
		G_VehFadeMatAlpha[G_VehFadeMatCount] = material->color.alpha;
		G_VehFadeMatCount++;
		material->color.alpha = (uint8_t)((material->color.alpha * alpha + 127) / 255);
	}
	return atomic;
}

static void VehFade_ScaleClumpAlpha(RpClump* clump, int alpha)
{
	if (clump) RpClumpForAllAtomics(clump, VehFade_ScaleAtomicAlphaCB, (void*)(intptr_t)alpha);
}

static void VehFade_RestoreAlpha()
{
	for (int i = 0; i < G_VehFadeMatCount; i++) G_VehFadeMat[i]->color.alpha = G_VehFadeMatAlpha[i];
	for (int i = 0; i < G_VehFadeGeoCount; i++) RpGeometrySetFlags(G_VehFadeGeo[i], G_VehFadeGeoFlags[i]);
	G_VehFadeMatCount = 0;
	G_VehFadeGeoCount = 0;
}

// Direct3D 9 render states through the engine's cache (RwD3D9SetRenderState / RwD3D9GetRenderState), which flushes it before the next draw
static const unsigned int kD3DRS_SRCBLEND = 19, kD3DRS_DESTBLEND = 20, kD3DRS_COLORWRITEENABLE = 168, kD3DRS_BLENDFACTOR = 193;
static const unsigned int kD3DBLEND_BLENDFACTOR = 14, kD3DBLEND_INVBLENDFACTOR = 15;

static inline void VehFade_SetD3DState(unsigned int state, unsigned int value)
{
	((void(__cdecl*)(unsigned int, unsigned int))0x7FC2D0)(state, value);
}

static inline unsigned int VehFade_GetD3DState(unsigned int state)
{
	unsigned int value = 0;
	((void(__cdecl*)(unsigned int, unsigned int*))0x7FC320)(state, &value);
	return value;
}

static inline void VehFade_SetColorWrite(unsigned int mask)
{
	VehFade_SetD3DState(kD3DRS_COLORWRITEENABLE, mask);
}

// Does the graphics device support D3DBLEND_BLENDFACTOR / D3DBLEND_INVBLENDFACTOR (D3DPBLENDCAPS_BLENDFACTOR in SrcBlendCaps and DestBlendCaps)?
// Asked once. Every Direct3D 9 device that the game can run on does, but the answer decides how pass 2 blends, so it is not assumed.
static bool VehFade_BlendFactorSupported()
{
	static bool checked = false, supported = false;
	if (!checked)
	{
		checked = true;
		void* device = *(void**)0xC97C28; // the IDirect3DDevice9 of the engine
		if (device)
		{
			typedef long(__stdcall* GetDeviceCapsFn)(void*, void*);
			GetDeviceCapsFn getDeviceCaps = (*(GetDeviceCapsFn**)device)[7]; // IDirect3DDevice9::GetDeviceCaps
			alignas(8) uint8_t caps[512] = {};								 // D3DCAPS9 is 304 bytes
			if (getDeviceCaps(device, caps) >= 0)
			{
				const uint32_t srcCaps = *(uint32_t*)(caps + 0x2C), destCaps = *(uint32_t*)(caps + 0x30);
				supported = (srcCaps & 0x2000) && (destCaps & 0x2000);
			}
		}
	}
	return supported;
}

// A boat draws its see-through atomics (windscreens...) into a list of its own that the game draws after every entity, with the full alpha: they
// would not fade with the boat. While a boat fades they are drawn like its other atomics: RenderVehicleHiDetailAlphaCB_Boat (0x7344A0) is swapped
// for RenderVehicleHiDetailCB_Boat (0x733550), which draws every atomic at once, and swapped back afterwards.
static RpAtomic* G_VehFadeSwapped[16];
static int G_VehFadeSwappedCount;

static RpAtomic* VehFade_SwapBoatCallbackCB(RpAtomic* atomic, void*)
{
	if (G_VehFadeSwappedCount < 16 && atomic->renderCallBack == (RpAtomicCallBackRender)0x7344A0)
	{
		atomic->renderCallBack = (RpAtomicCallBackRender)0x733550;
		G_VehFadeSwapped[G_VehFadeSwappedCount++] = atomic;
	}
	return atomic;
}

static void VehFade_RestoreBoatCallbacks()
{
	for (int i = 0; i < G_VehFadeSwappedCount; i++) G_VehFadeSwapped[i]->renderCallBack = (RpAtomicCallBackRender)0x7344A0;
	G_VehFadeSwappedCount = 0;
}

// entity->Render(), the virtual call the game makes in RenderOneNonRoad (CEntity vtable + 0x48)
static inline void VehFade_CallRender(CEntity* entity)
{
	typedef void(__thiscall* RenderFn)(CEntity*);
	(*(RenderFn**)entity)[0x48 / 4](entity);
}

static void VehFade_DrawParts(CVehicle* veh)
{
	// The occupants are drawn the way the game draws them before the vehicle: back faces culled. SetupRender (already done) switched the culling off for the vehicle.
	void* cullMode = nullptr;
	RwRenderStateGet(rwRENDERSTATECULLMODE, &cullMode);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLBACK);
	veh->RenderDriverAndPassengers();
	RwRenderStateSet(rwRENDERSTATECULLMODE, cullMode);
	VehFade_CallRender(veh);
}

// The see-through parts (windows...): the game draws them right after the vehicle, with its "being rendered" flag set
static void VehFade_RenderAlphaList(CVehicle* veh)
{
	uint32_t& entityFlags = *(uint32_t*)((uint8_t*)veh + 0x1C);
	const bool hadFlag = (entityFlags & 0x2000) != 0;
	entityFlags |= 0x2000;
	CVisibilityPlugins::RenderAlphaAtomics();
	if (!hadFlag) entityFlags &= ~0x2000u;
}

static void VehFade_RenderTwoPass(CVehicle* veh, int alpha)
{
	// CAutomobile::Render draws with an alpha test reference of 1, the other vehicles with the 100 the game uses for entities: with 100 the faint
	// fragments of a fading vehicle would be cut away. Use 1 in both passes so they cut the same pixels.
	void* alphaRef = nullptr;
	RwRenderStateGet((RwRenderState)30, &alphaRef); // rwRENDERSTATEALPHATESTFUNCTIONREF
	RwRenderStateSet((RwRenderState)30, (void*)1);

	if (veh->m_nVehicleClass == VEHICLE_BOAT) RpClumpForAllAtomics(veh->m_pRwClump, VehFade_SwapBoatCallbackCB, nullptr);

	// 1: depth. The see-through parts count too, where they are solid (the doors and bonnet are in that list when they have a window in them).
	VehFade_SetColorWrite(0);
	VehFade_DrawParts(veh);
	RwRenderStateSet((RwRenderState)30, (void*)240);
	VehFade_RenderAlphaList(veh);
	RwRenderStateSet((RwRenderState)30, (void*)1);
	VehFade_SetColorWrite(0xF);
	CVisibilityPlugins::InitAlphaAtomicList(); // forget what pass 1 queued: pass 2 queues it again

	// 2: colour
	VehFade_ScaleClumpAlpha(veh->m_pRwClump, alpha);
	if (veh->m_pDriver) VehFade_ScaleClumpAlpha(veh->m_pDriver->m_pRwClump, alpha);
	for (int i = 0; i < 8; i++)
		if (veh->m_apPassengers[i]) VehFade_ScaleClumpAlpha(veh->m_apPassengers[i]->m_pRwClump, alpha);

	const bool blendFactor = VehFade_BlendFactorSupported();
	const unsigned int srcBlend = VehFade_GetD3DState(kD3DRS_SRCBLEND), destBlend = VehFade_GetD3DState(kD3DRS_DESTBLEND);
	const unsigned int factor = VehFade_GetD3DState(kD3DRS_BLENDFACTOR);
	if (blendFactor)
	{
		// every part blends with the vehicle alpha, no matter what alpha its material or vertices have
		VehFade_SetD3DState(kD3DRS_SRCBLEND, kD3DBLEND_BLENDFACTOR);
		VehFade_SetD3DState(kD3DRS_DESTBLEND, kD3DBLEND_INVBLENDFACTOR);
		VehFade_SetD3DState(kD3DRS_BLENDFACTOR, (unsigned int)alpha * 0x01010101u);
	}
	VehFade_DrawParts(veh);
	if (blendFactor)
	{
		// the see-through parts keep their own transparency (their material alpha is already scaled)
		VehFade_SetD3DState(kD3DRS_SRCBLEND, srcBlend);
		VehFade_SetD3DState(kD3DRS_DESTBLEND, destBlend);
	}
	VehFade_RenderAlphaList(veh);
	CVisibilityPlugins::InitAlphaAtomicList(); // done: the game's own RenderAlphaAtomics call that follows has nothing left to draw
	if (blendFactor) VehFade_SetD3DState(kD3DRS_BLENDFACTOR, factor);

	VehFade_RestoreAlpha();
	VehFade_RestoreBoatCallbacks();
	RwRenderStateSet((RwRenderState)30, alphaRef);
}

// Replaces the "entity->Render()" calls of CRenderer::RenderOneNonRoad
static void __fastcall VehFade_RenderEntity(CEntity* entity)
{
	// A helicopter or a plane is drawn with ms_bigVehicleLod0Dist set to its own draw distance (AirVehDrawDist), see above
	float* bigVehicleLod0Dist = (float*)0xC88038;
	float savedBigVehicleLod0Dist = 0.0f;
	bool air = false;
	if (MixSets::G_AirVehDrawDist > 0.0f && entity->m_nType == ENTITY_TYPE_VEHICLE && VehFade_IsAirClass(((CVehicle*)entity)->m_nVehicleClass))
	{
		savedBigVehicleLod0Dist = *bigVehicleLod0Dist;
		*bigVehicleLod0Dist = AirVehLod1Dist();
		air = true;
	}

	const int alpha = VehFade_FadeAlpha(entity);
	if (alpha < 0) VehFade_CallRender(entity);
	else if (alpha > 0) VehFade_RenderTwoPass((CVehicle*)entity, alpha);
	// alpha 0: nothing to draw (VehicleUpdateClumpAlpha_Smooth also takes such a vehicle out of the render lists)

	if (air) *bigVehicleLod0Dist = savedBigVehicleLod0Dist;
}

// Replaces the CVehicle::RenderDriverAndPassengers call of CRenderer::RenderOneNonRoad: a fading vehicle draws its occupants inside its two passes
static void __fastcall VehFade_RenderOccupants(CVehicle* veh)
{
	if (VehFade_FadeAlpha(veh) < 0) veh->RenderDriverAndPassengers();
}

// Replaces the CShadows::StoreShadowForVehicle calls: the shadow under a fading vehicle fades with it
static void __cdecl VehFade_StoreShadowForVehicle(CVehicle* veh, int type)
{
	const int alpha = VehFade_FadeAlpha(veh);
	if (alpha < 0) { ((void(__cdecl*)(CVehicle*, int))0x70BDA0)(veh, type); return; }
	unsigned short& strength = CTimeCycle::m_CurrentColours.m_nShadowStrength;
	const unsigned short saved = strength;
	strength = (unsigned short)(saved * alpha / 255);
	((void(__cdecl*)(CVehicle*, int))0x70BDA0)(veh, type);
	strength = saved;
}

void MixSets::InstallVehFadeHiDetail()
{
	// The hooks stay in the game for good. This also runs again when the ini is reloaded: nothing to redo then.
	static bool installed = false;
	if (installed) return;

	// The code of CRenderer::RenderOneNonRoad this replaces, checked first so that nothing is touched in an exe that doesn't match.
	static const uint8_t renderA[7] = { 0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x50, 0x48 }; // mov eax,[esi] / mov ecx,esi / call [eax+48h]
	static const uint8_t renderB[7] = { 0x8B, 0x16, 0x8B, 0xCE, 0xFF, 0x52, 0x48 }; // mov edx,[esi] / mov ecx,esi / call [edx+48h]
	if (memcmp((const void*)0x5532F3, renderA, 7) != 0 || memcmp((const void*)0x553301, renderB, 7) != 0) return;
	if (*(uint8_t*)0x5532A2 != 0xE8 || (0x5532A2 + 5 + *(int32_t*)0x5532A3) != 0x6D3D60) return; // call CVehicle::RenderDriverAndPassengers
	installed = true;

	// "mov ecx,esi" stays, the virtual call becomes a call to our function (which takes the entity in ecx, like Render does)
	static const uint8_t movEcxEsi[7] = { 0x8B, 0xCE, 0x90, 0x90, 0x90, 0x90, 0x90 };
	patch::SetRaw(0x5532F3, (void*)movEcxEsi, 7);
	patch::RedirectCall(0x5532F5, (void*)&VehFade_RenderEntity);
	patch::SetRaw(0x553301, (void*)movEcxEsi, 7);
	patch::RedirectCall(0x553303, (void*)&VehFade_RenderEntity);
	patch::RedirectCall(0x5532A2, (void*)&VehFade_RenderOccupants);

	// The shadow of the vehicle (called from the PreRender of each kind of vehicle)
	static const uintptr_t shadowCalls[] = { 0x6ABCF5, 0x6BD667, 0x6C0B21, 0x6C58A0, 0x6CA73A };
	for (uintptr_t address : shadowCalls)
	{
		if (*(uint8_t*)address == 0xE8 && (address + 5 + *(int32_t*)(address + 1)) == 0x70BDA0)
			patch::RedirectCall(address, (void*)&VehFade_StoreShadowForVehicle);
	}
}

// Replacement for CVisibilityPlugins::VehicleVisibilityCB (0x7336F0), the callback of the clump of every vehicle but trains and the fake planes: the
// vehicle is not drawn beyond ms_vehicleLod1Dist, and inside it only when its bounding sphere is in the view frustum. Same thing, except that helicopters
// and planes (told apart by the vehicle type of the model info the frame of the clump points to) use AirVehDrawDist.
static int __cdecl VehicleVisibilityCB_AirDist(RpClump* clump)
{
	RwFrame* frame = RpClumpGetFrame(clump);
	const RwMatrix* matrix = RwFrameGetLTM(frame);
	const RwV3d* camera = *(const RwV3d**)0xC88050; // CVisibilityPlugins::ms_pCameraPosn
	const float dx = matrix->pos.x - camera->x, dy = matrix->pos.y - camera->y, dz = matrix->pos.z - camera->z;
	const float distSq = dx * dx + dy * dy + dz * dz;

	float limit = *(float*)0xC8803C; // ms_vehicleLod1Dist
	if (MixSets::G_AirVehDrawDist > 0.0f)
	{
		const int pluginOffset = *(int*)0x8D6090; // CVisibilityPlugins::ms_framePluginOffset: the frame holds the CClumpModelInfo of the vehicle
		if (pluginOffset > 0)
		{
			const uint8_t* modelInfo = *(const uint8_t**)((uint8_t*)frame + pluginOffset);
			if (modelInfo && VehFade_IsAirClass((eVehicleType)(*(const int*)(modelInfo + 0x3C)))) // CVehicleModelInfo::m_nVehicleType
				limit = AirVehLod1Dist();
		}
	}
	if (!(distSq > limit)) return ((int(__cdecl*)(RpClump*))0x732A40)(clump); // CVisibilityPlugins::FrustumSphereCB
	return 0;
}

void MixSets::InstallAirVehDrawDist()
{
	// The hook stays in the game for good (it does what the original does while AirVehDrawDist is 0). Also runs again when the ini is reloaded.
	static bool installed = false;
	if (installed) return;

	// the start of VehicleVisibilityCB (push esi / mov esi,[esp+8] / mov eax,[esi+4]) and its compare with ms_vehicleLod1Dist (fcomp [0xC8803C])
	static const uint8_t start[8] = { 0x56, 0x8B, 0x74, 0x24, 0x08, 0x8B, 0x46, 0x04 };
	static const uint8_t compare[6] = { 0xD8, 0x1D, 0x3C, 0x80, 0xC8, 0x00 };
	if (memcmp((const void*)0x7336F0, start, sizeof start) != 0 || memcmp((const void*)0x73372B, compare, sizeof compare) != 0) return;
	installed = true;
	patch::RedirectJump(0x7336F0, (void*)&VehicleVisibilityCB_AirDist);
}

// True when the vehicle can't be seen from the camera right now: outside the view frustum, or every one of a few rays from the camera to the
// vehicle (centre, roof, left and right of it) is blocked by buildings/objects. Biased towards "visible": a single clear ray is enough, see-through
// surfaces (fences, glass) and objects the game's own camera ignores (lamp posts, signs...) never block, and the other vehicles/peds don't count.
static bool VehFade_IsHiddenFromView(CVehicle* veh, const CVector& camPos)
{
	CVector centre = veh->GetBoundCentre();
	const float radius = veh->GetBoundRadius();
	if (!TheCamera.IsSphereVisible(centre, radius))
		return true;

	CVector dir = centre - camPos;
	const float flat = sqrtf(dir.x * dir.x + dir.y * dir.y);
	// horizontal unit vector perpendicular to the view direction (any direction when looking straight up/down)
	CVector side = flat > 0.001f ? CVector(-dir.y / flat, dir.x / flat, 0.0f) : CVector(1.0f, 0.0f, 0.0f);
	const float lateral = radius * 0.7f;
	const CVector targets[4] = {
		centre,
		CVector(centre.x, centre.y, centre.z + radius * 0.6f),
		CVector(centre.x + side.x * lateral, centre.y + side.y * lateral, centre.z),
		CVector(centre.x - side.x * lateral, centre.y - side.y * lateral, centre.z)
	};
	for (const CVector& target : targets)
	{
		if (CWorld::GetIsLineOfSightClear(camPos, target, true, false, false, true, false, true, true))
			return false;
	}
	return true;
}

// True when the vehicle can't be seen from any camera. With New 2 Player Deluxe in split screen the second player has a camera of his own: it
// is tested the way N2PD asks for, by making it TheCamera for the duration of the test (and giving it back right after).
static bool VehFade_IsHiddenFromAllCameras(CVehicle* veh)
{
	if (!VehFade_IsHiddenFromView(veh, TheCamera.GetPosition())) return false;
	if (G_N2PD.N2PD_SetCamera && G_N2PD.N2PD_SetCamera(1))
	{
		const CVector camPos = TheCamera.GetPosition(); // player 2's
		const bool hidden = VehFade_IsHiddenFromView(veh, camPos);
		G_N2PD.N2PD_SetCamera(0);
		return hidden;
	}
	return true;
}

static inline float VehFade_DistanceTo(const CVector& a, const CVector& b)
{
	const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

// A vehicle that has faded out completely is taken out of the render lists with CEntity::bIsVisible (the flag the script command SET_CAR_VISIBLE
// changes): it is still there and simulated, but it is neither drawn nor PreRendered (no shadow, lights or effects). It is shown again as soon as
// it starts to fade in. Only what is hidden here is shown again here, so a vehicle that a script made invisible stays invisible.
// (G_VehFadeHidden, at the top of the file, holds them)
static void VehFade_UpdateCulling(CVehicle* veh, int alpha)
{
	if (alpha <= 2)
	{
		if (veh->bIsVisible)
		{
			veh->bIsVisible = false;
			G_VehFadeHidden.insert(veh);
		}
	}
	else if (!G_VehFadeHidden.empty())
	{
		auto it = G_VehFadeHidden.find(veh);
		if (it != G_VehFadeHidden.end())
		{
			veh->bIsVisible = true;
			G_VehFadeHidden.erase(it);
		}
	}
}

// Replacement for CVehicle::UpdateClumpAlpha (0x6D2980), installed when [Densities] VehFadeTime, VehFadeDist, VehFadeSkipNear or VehFadeSkipHidden is set.
// The original changes the clump alpha by a fixed +16 (fade in) or -8 (fade out) per *frame*. The spawn fade-in therefore lasts
// 0.53 s at 30 FPS, 0.27 s at 60 FPS and 0.13 s at 120 FPS, so with a long draw distance (cars spawn inside the visible range) they
// look like they pop in. This version:
//  - steps the alpha by elapsed time (CTimer::ms_fTimeStep, 1/50 s units) so the fade lasts VehFadeTime seconds at any frame rate
//    (fade out takes twice as long, same ratio as the original);
//  - optionally (VehFadeDist > 0) caps the alpha near the distance where the game stops drawing vehicles
//    (CVisibilityPlugins::ms_vehicleLod1Dist, or AirVehDrawDist's for helicopters and planes, a hard cut otherwise) so vehicles fade out/in over the
//    last VehFadeDist metres before their own cutoff;
//  - optionally skips the fade-in where it can't be (or shouldn't be) noticed: closer than VehFadeSkipNear metres to the camera, or (VehFadeSkipHidden)
//    while the vehicle is out of view or hidden behind buildings/objects, so it is already solid when it comes into view;
//  - takes a vehicle that is completely faded out out of the render lists (VehFade_UpdateCulling), so it costs nothing until it fades in.
// With New 2 Player Deluxe in split screen the distances are to the nearest of both cameras (or player 2's ped), and a vehicle counts as hidden only
// when it is hidden from both: otherwise vehicles near player 2 and far from player 1 would fade out in front of player 2. The vehicles of both players
// are left alone. A towed vehicle (trailer) follows the alpha of the vehicle that tows it.
// The alpha follows its target every frame and vehicles are processed every frame: the only state kept besides the clump alpha is the set of
// vehicles that were hidden.
void __fastcall VehicleUpdateClumpAlpha_Smooth(CVehicle* _this, int)
{
	RpClump* clump = _this->m_pRwClump;
	if (!clump) return;

	int alpha = CVisibilityPlugins::GetClumpAlpha(clump);

	const float perSecond = 255.0f / MixSets::G_VehFadeTime;
	const float dt = CTimer::ms_fTimeStep * 0.02f;
	int stepIn = (int)(perSecond * dt + 0.5f);
	if (stepIn < 1) stepIn = 1;
	int stepOut = (int)(perSecond * 0.5f * dt + 0.5f);
	if (stepOut < 1) stepOut = 1;

	// Trains and the big fixed-wing planes are never distance culled by the game, and the vehicles the players are in are left alone.
	const bool distanceChecks = (MixSets::G_VehFadeDist > 0.0f || MixSets::G_VehFadeSkipNear > 0.0f || MixSets::G_VehFadeSkipHidden)
		&& _this->m_nVehicleClass != VEHICLE_TRAIN && _this->m_nVehicleClass != VEHICLE_FPLANE
		&& _this != FindPlayerVehicle(-1, false) && _this != FindPlayerVehicle(0, false) && _this != FindPlayerVehicle(1, false);
	float dist = 0.0f;
	if (distanceChecks)
	{
		// the nearest camera (or player 2's ped): what is far from player 1 can be right next to player 2
		const CVector& vehPos = _this->GetPosition();
		dist = VehFade_DistanceTo(vehPos, TheCamera.GetPosition());
		const N2PDViewers& viewers = GetN2PDViewers();
		if (viewers.hasCamera)
		{
			const float dist2 = VehFade_DistanceTo(vehPos, viewers.camera);
			if (dist2 < dist) dist = dist2;
		}
		if (viewers.hasPed)
		{
			const float dist2 = VehFade_DistanceTo(vehPos, viewers.ped);
			if (dist2 < dist) dist = dist2;
		}
	}

	// Distance fade band (VehFadeDist): alpha is capped between (cull - band) and cull, where cull is the distance the game stops drawing vehicles.
	bool inBand = false;
	float cull = 0.0f, band = 0.0f;
	if (distanceChecks && MixSets::G_VehFadeDist > 0.0f)
	{
		const float cullSq = VehFade_CullDistSq(_this); // squared distance beyond which this vehicle is not drawn
		if (cullSq > 1.0f)
		{
			cull = sqrtf(cullSq);
			band = MixSets::G_VehFadeDist;
			if (band > cull) band = cull;
			inBand = dist > cull - band;
		}
	}

	if (_this->bFadeOut)
	{
		alpha -= stepOut;
		if (alpha < 0) alpha = 0;
	}
	else if (alpha < 255)
	{
		alpha += stepIn;
		if (alpha > 255) alpha = 255;

		// Skip the spawn fade-in: very close to the camera, or (checked every third frame per vehicle, it is the only costly part) not visible.
		// Vehicles inside the distance band are left to the distance fade.
		if (alpha < 255 && distanceChecks && !inBand)
		{
			if (MixSets::G_VehFadeSkipNear > 0.0f && dist < MixSets::G_VehFadeSkipNear)
				alpha = 255;
			else if (MixSets::G_VehFadeSkipHidden && (CTimer::m_FrameCounter + _this->m_nRandomSeed) % 3 == 0
				&& VehFade_IsHiddenFromAllCameras(_this))
				alpha = 255;
		}
	}

	// A towed vehicle (a trailer behind its cab) never has an alpha of its own: the game creates and removes it together with the vehicle that tows it
	// and only ever fades that one, so the trailer would pop while its cab fades. It follows the alpha of its cab. (The distance band below still
	// applies to it, as it has a distance of its own.)
	if (CVehicle* tractor = _this->m_pTractor)
	{
		if (tractor->m_pRwClump)
		{
			const int tractorAlpha = CVisibilityPlugins::GetClumpAlpha(tractor->m_pRwClump);
			if (alpha > tractorAlpha) alpha = tractorAlpha;
		}
	}

	if (inBand)
	{
		if (dist >= cull) alpha = 0;
		else
		{
			int target = (int)(255.0f * (cull - dist) / band);
			if (alpha > target) alpha = target;
		}
	}

	CVisibilityPlugins::SetClumpAlpha(clump, alpha);
	VehFade_UpdateCulling(_this, alpha);
}

// ---- Vehicle audio: sound pointers that no longer point at the sound they were made for ----
// Every CAEVehicleAudioEntity keeps raw pointers into the sound manager's array of 300 sounds (engine sounds, road noise, reverse gear,
// flat tyre, horn, sirens) and writes its volume and pitch through them every frame. The game clears them when the sound ends, but if one
// is ever left behind, the entity keeps "updating" whatever sound is in that slot now: another vehicle's engine, footsteps, gunfire...
// All of them end up with that entity's volume. This is what makes random sounds suddenly jump to a fixed loud level.
namespace
{
	const int kAESoundCount = 300;

	struct VehSoundField
	{
		const char* name;
		CAESound**  ptr;
		short*      type;    // road noise / flat tyre / reverse gear remember which sfx they play (always in bank slot 19, VEHICLE_GEN)
		bool        generic;
	};

	CAESound* AESoundsBase() { return (CAESound*)(uintptr_t)(0xB62CB0 + 4); }

	int GetVehicleSoundFields(CAEVehicleAudioEntity& ae, VehSoundField* out)
	{
		int n = 0;
		for (int i = 0; i < 12; i++) out[n++] = { "engine", &ae.m_aEngineSounds[i].m_pSound, nullptr, false };
		out[n++] = { "roadNoise", &ae.m_pRoadNoiseSound, &ae.m_nRoadNoiseSoundType, true };
		out[n++] = { "flatTyre", &ae.m_pFlatTyreSound, &ae.m_nFlatTyreSoundType, true };
		out[n++] = { "reverse", &ae.m_pReverseGearSound, &ae.m_nReverseGearSoundType, true };
		out[n++] = { "horn", &ae.m_pHornTonSound, nullptr, false };
		out[n++] = { "siren", &ae.m_pSirenSound, nullptr, false };
		out[n++] = { "policeSiren", &ae.m_pPoliceSirenSound, nullptr, false };
		return n;
	}

	// 0 = fine. Otherwise why this pointer cannot be a live sound that belongs to this audio entity:
	// 1 = not a sound of the sound manager, 2 = that slot was freed, 3 = the slot now belongs to another audio entity,
	// 4 = the slot holds a different sound than the one this pointer was made for
	int CheckVehicleSoundPtr(const VehSoundField& f, CAEAudioEntity* owner)
	{
		CAESound* p = *f.ptr;
		if (!p) return 0;
		uintptr_t a = (uintptr_t)p, b = (uintptr_t)AESoundsBase();
		if (a < b || a >= b + kAESoundCount * sizeof(CAESound) || (a - b) % sizeof(CAESound) != 0) return 1;
		if (!p->m_nIsUsed) return 2;
		if (p->m_pBaseAudio != owner) return 3;
		if (f.generic && (p->m_nBankSlotId != 19 || p->m_nSoundIdInSlot != *f.type)) return 4;
		return 0;
	}

	const char* StaleReasonName(int why)
	{
		switch (why)
		{
		case 1: return "not a sound slot";
		case 2: return "slot freed";
		case 3: return "slot owned by another audio entity";
		case 4: return "slot holds a different sound";
		case 5: return "same slot as the entity's own road/reverse/flat-tyre sound";
		}
		return "?";
	}
}

// [Audio] FixStaleVehSounds = 1: once per frame, drops vehicle audio pointers that no longer point at their own sound (see above).
void MixSets::FixStaleVehicleSounds()
{
	auto* pool = CPools::ms_pVehiclePool;
	if (!pool) return;

	static int logged = 0;
	static unsigned totalCleared = 0;

	for (int i = 0; i < pool->m_nSize; i++)
	{
		CVehicle* veh = pool->GetAt(i);
		if (!veh) continue;

		CAEVehicleAudioEntity& ae = veh->m_vehicleAudio;

		// Nothing to check while the entity holds no sound pointer at all (most vehicles away from the player)
		bool anySound = ae.m_pRoadNoiseSound || ae.m_pFlatTyreSound || ae.m_pReverseGearSound || ae.m_pHornTonSound || ae.m_pSirenSound || ae.m_pPoliceSirenSound;
		for (int e = 0; !anySound && e < 12; e++) anySound = ae.m_aEngineSounds[e].m_pSound != nullptr;
		if (!anySound) continue;

		CAEAudioEntity* owner = &ae;
		VehSoundField f[20];
		const int n = GetVehicleSoundFields(ae, f);

		for (int k = 0; k < n; k++)
		{
			int why = CheckVehicleSoundPtr(f[k], owner);
			// An engine entry pointing at the very sound the entity also keeps as road noise / reverse gear / flat tyre can only be a leftover
			if (!why && !f[k].generic && f[k].ptr && *f[k].ptr)
			{
				for (int j = 0; j < n; j++)
					if (f[j].generic && *f[j].ptr == *f[k].ptr) { why = 5; break; }
			}
			if (!why) continue;

			CAESound* s = *f[k].ptr;
			if (logged < 100)
			{
				logged++;
				lg << "[FixStaleVehSounds] vehicle model " << veh->m_nModelIndex << " field " << f[k].name << " pointed at slot ";
				if (why == 1) lg << "(outside the sound array)";
				else lg << (int)(((uintptr_t)s - (uintptr_t)AESoundsBase()) / sizeof(CAESound)) << " (bank " << s->m_nBankSlotId << " sfx " << s->m_nSoundIdInSlot
					<< " vol " << s->m_fVolume << ")";
				lg << ": " << StaleReasonName(why) << ", cleared\n";
				lg.flush();
			}
			*f[k].ptr = nullptr;
			if (f[k].type) *f[k].type = -1; // so the entity asks for a fresh sound next frame
			totalCleared++;
		}
	}
	(void)totalCleared;
}

// Optional diagnostic ([Experimental] LogAudioStats = 1): every 5 seconds, writes to MixSets.log how full the game's audio
// structures are, which active sounds are the loudest and who owns them, and whether data that should never change at runtime
// (the per-event volume table and the vehicle-audio config floats) has been overwritten. Meant to find what breaks the audio over time.
void MixSets::LogAudioStats()
{
	static DWORD lastLog = 0;
	DWORD now = GetTickCount();
	if (lastLog != 0 && (DWORD)(now - lastLog) < 5000) return;
	lastLog = now ? now : 1;

	// CAESoundManager is at 0xB62CB0: uint16 numPhysicalChannels; int16 audioHandle; CAESound sounds[300]; ...
	const int kNumSounds = 300;
	CAESound* sounds = (CAESound*)(uintptr_t)(0xB62CB0 + 4);

	std::vector<int> active;
	int frontEnd = 0, requestUpdates = 0;
	for (int i = 0; i < kNumSounds; i++)
	{
		CAESound& s = sounds[i];
		if (!s.m_nIsUsed) continue;
		active.push_back(i);
		if (s.m_nEnvironmentFlags & SOUND_FRONT_END) frontEnd++;
		if (s.m_nEnvironmentFlags & SOUND_REQUEST_UPDATES) requestUpdates++;
	}
	// Loudest first. A NaN volume (corrupted sound) is ranked as the loudest so it can't be missed, and keeps the comparison a valid ordering.
	auto volKey = [&](int i) { float v = sounds[i].m_fFinalVolume; return (v != v) ? 1.0e30f : v; };
	std::sort(active.begin(), active.end(), [&](int a, int b) { return volKey(a) > volKey(b); });

	int dummyBanksInUse = 0;
	for (auto& slot : CAEVehicleAudioEntity::s_DummyEngineSlots)
		if (slot.m_nUsageCount > 0) dummyBanksInUse++;

	int vehUsed = 0, vehSize = 0, pedUsed = 0, pedSize = 0;
	if (CPools::ms_pVehiclePool) { vehUsed = (int)CPools::ms_pVehiclePool->GetNoOfUsedSpaces(); vehSize = CPools::ms_pVehiclePool->m_nSize; }
	if (CPools::ms_pPedPool) { pedUsed = (int)CPools::ms_pPedPool->GetNoOfUsedSpaces(); pedSize = CPools::ms_pPedPool->m_nSize; }

	std::time_t t = std::time(nullptr);
	std::tm tmv;
	localtime_s(&tmv, &t);
	char timeBuf[16];
	std::strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", &tmv);

	std::ostringstream o;
	o.setf(std::ios::fixed);
	o.precision(1);
	o << "[AudioStats " << timeBuf << "] sounds " << active.size() << "/" << kNumSounds
	  << " (frontEnd " << frontEnd << ", requestUpdates " << requestUpdates << ")"
	  << " | engineBanksInUse " << dummyBanksInUse << "/10"
	  << " | vehicles " << vehUsed << "/" << vehSize
	  << " | peds " << pedUsed << "/" << pedSize << "\n";

	// Index of a sound inside the sound manager's array: -1 = none, -2 = points outside the array
	auto soundIndex = [&](CAESound* p) -> int {
		if (!p) return -1;
		uintptr_t a = (uintptr_t)p, b = (uintptr_t)sounds;
		if (a >= b && a < b + kNumSounds * sizeof(CAESound)) return (int)((a - b) / sizeof(CAESound));
		return -2;
	};

	// The player's vehicle: its own base volume and the sounds it believes it owns
	CVehicle* pv = FindPlayerVehicle(-1, false);
	CAEAudioEntity* pvAudio = nullptr;
	if (pv)
	{
		CAEVehicleAudioEntity& ae = pv->m_vehicleAudio;
		pvAudio = &ae;
		float spd = std::sqrt(pv->m_vecMoveSpeed.x * pv->m_vecMoveSpeed.x + pv->m_vecMoveSpeed.y * pv->m_vecMoveSpeed.y + pv->m_vecMoveSpeed.z * pv->m_vecMoveSpeed.z);
		o << "    playerVeh model " << pv->m_nModelIndex << " speed " << spd
		  << " eventVol " << ae.m_fGeneralVehicleSoundVolume
		  << " | roadNoise type " << ae.m_nRoadNoiseSoundType << " slot " << soundIndex(ae.m_pRoadNoiseSound)
		  << " | reverse type " << ae.m_nReverseGearSoundType << " slot " << soundIndex(ae.m_pReverseGearSound)
		  << " | flatTyre type " << ae.m_nFlatTyreSoundType << " slot " << soundIndex(ae.m_pFlatTyreSound) << "\n";
	}
	else o << "    playerVeh none\n";

	// Which vehicle audio entities hold a pointer to a given sound, and whether that holder is the sound's owner. A holder that is not
	// the owner is a stale pointer: that entity keeps writing its volume into a sound that is not its own.
	auto* vpool = CPools::ms_pVehiclePool;
	auto holdersOf = [&](CAESound* snd) {
		std::ostringstream h;
		int shown = 0;
		if (vpool)
		{
			for (int i = 0; i < vpool->m_nSize; i++)
			{
				CVehicle* v = vpool->GetAt(i);
				if (!v) continue;
				VehSoundField f[20];
				const int n = GetVehicleSoundFields(v->m_vehicleAudio, f);
				for (int k = 0; k < n; k++)
				{
					if (*f[k].ptr != snd) continue;
					if (shown++ < 6)
						h << " [veh model " << v->m_nModelIndex << (v == pv ? " (player)" : "") << " " << f[k].name
						  << (snd->m_pBaseAudio == &v->m_vehicleAudio ? " owner" : " NOT-OWNER") << "]";
				}
			}
		}
		if (!shown) h << " nobody";
		return h.str();
	};

	// Every sound pointer the player's vehicle has set (slot index), flagged when it can't be a live sound of its own
	if (pv)
	{
		VehSoundField f[20];
		const int n = GetVehicleSoundFields(pv->m_vehicleAudio, f);
		o << "    playerVeh sound pointers:";
		for (int k = 0; k < n; k++)
		{
			if (!*f[k].ptr) continue;
			int why = CheckVehicleSoundPtr(f[k], pvAudio);
			o << " " << f[k].name << "->" << soundIndex(*f[k].ptr) << (why ? " (STALE: " : "") << (why ? StaleReasonName(why) : "") << (why ? ")" : "");
		}
		o << "\n";
	}

	// Stale pointers across all vehicles right now (FixStaleVehSounds clears them every frame; this is sampled before it runs)
	if (vpool)
	{
		int stale = 0;
		std::ostringstream st;
		for (int i = 0; i < vpool->m_nSize; i++)
		{
			CVehicle* v = vpool->GetAt(i);
			if (!v) continue;
			VehSoundField f[20];
			const int n = GetVehicleSoundFields(v->m_vehicleAudio, f);
			for (int k = 0; k < n; k++)
			{
				int why = CheckVehicleSoundPtr(f[k], &v->m_vehicleAudio);
				if (!why) continue;
				if (stale++ < 4) st << " [model " << v->m_nModelIndex << " " << f[k].name << " slot " << soundIndex(*f[k].ptr) << ": " << StaleReasonName(why) << "]";
			}
		}
		o << "    staleVehicleSoundPointers " << stale << st.str() << "\n";
	}

	// Loudest sounds right now: bank slot / sfx / event tell what the sound is; camDist shows how far from the camera it is;
	// owner shows whether it belongs to the player's vehicle audio, another audio entity, or nothing (an orphaned, never-updated sound)
	for (size_t n = 0; n < active.size() && n < 5; n++)
	{
		CAESound& s = sounds[active[n]];
		o << "    #" << n << " slot " << active[n]
		  << " bank " << s.m_nBankSlotId << " sfx " << s.m_nSoundIdInSlot << " event " << s.m_nEvent
		  << " finalVol " << s.m_fFinalVolume << " vol " << s.m_fVolume
		  << " camDist " << s.m_fCurrCamDist
		  << " flags 0x" << std::hex << s.m_nEnvironmentFlags << std::dec
		  << " owner " << (!s.m_pBaseAudio ? "NONE" : (s.m_pBaseAudio == pvAudio ? "playerVeh" : "other"))
		  << " physEnt " << (s.m_pPhysicalEntity ? "yes" : "no") << " | heldBy" << holdersOf(&s) << "\n";
	}

	// Any other sound with a positive volume (normal sounds are at or below 0 dB, except aircraft)
	{
		int shown = 0;
		for (size_t n = 5; n < active.size() && shown < 6; n++)
		{
			CAESound& s = sounds[active[n]];
			if (!(s.m_fVolume > 0.5f)) continue;
			shown++;
			o << "    +vol slot " << active[n] << " bank " << s.m_nBankSlotId << " sfx " << s.m_nSoundIdInSlot << " vol " << s.m_fVolume
			  << " finalVol " << s.m_fFinalVolume << " camDist " << s.m_fCurrCamDist << " heldBy" << holdersOf(&s) << "\n";
		}
	}

	// Watches for data that must not change at runtime. The first sample is the baseline; later samples report any byte that differs.
	static std::vector<uint8_t> eventVolBase, cfgBase;
	static const uint8_t* eventVolPtr = nullptr;
	const size_t kEventVolSize = 45401;                                   // EVENTVOL.DAT, signed byte per audio event, heap allocated, pointer at 0xBD00F8
	const uint8_t* eventVol = *(const uint8_t* const*)(uintptr_t)0xBD00F8;
	const size_t kCfgSize = 0x300;
	const uint8_t* cfg = (const uint8_t*)(uintptr_t)0x8CBB00;             // vehicle audio config floats (0x8CBC24 - 0x8CBD98) live in here
	if (eventVol != eventVolPtr) { eventVolPtr = eventVol; eventVolBase.clear(); }
	auto watch = [&](const char* name, const uint8_t* cur, std::vector<uint8_t>& base, size_t size) {
		if (!cur) return;
		if (base.size() != size) { base.assign(cur, cur + size); o << "    watch " << name << ": baseline taken\n"; return; }
		size_t changed = 0;
		std::ostringstream d;
		for (size_t i = 0; i < size; i++)
			if (cur[i] != base[i]) { if (changed < 8) d << " [+" << i << "] " << (int)(int8_t)base[i] << "->" << (int)(int8_t)cur[i]; changed++; }
		if (changed) o << "    watch " << name << ": " << changed << " bytes CHANGED:" << d.str() << "\n";
	};
	watch("eventVolumeTable", eventVol, eventVolBase, kEventVolSize);
	watch("vehicleAudioConfig@0x8CBB00", cfg, cfgBase, kCfgSize);
	if (eventVol) o << "    eventVol[GENERAL_VEHICLE_SOUND=77] " << (int)(int8_t)eventVol[77] << " [WIND_RUSH=106] " << (int)(int8_t)eventVol[106] << "\n";

	lg << o.str();
	lg.flush();
}

uint8_t MixSets::CustomMaxAnisotropic()
{
	return MixSets::G_Anisotropic;
}

void MixSets::ForceHighMirrorRes_MirrorsCreateBuffer()
{
	// To make it compatible with SilentPatch
	FxQuality_e qualityBackup = g_fx.GetFxQuality();
	g_fx.SetFxQuality(FXQUALITY_VERY_HIGH);
	((void(__cdecl*)())MixSets::ORIGINAL_MirrorsCreateBuffer)();
	g_fx.SetFxQuality(qualityBackup);
}

///////////////////////////////////////////////////////////////////////////////////////////////////


void __declspec(naked) PedWeaponDrawDist_ASM()
{
	MixSets::G_PedWeaponDrawDist_Final = MixSets::G_PedWeaponDrawDist * TheCamera.m_fLODDistMultiplier;
	__asm {
		fld     MixSets::G_PedWeaponDrawDist_Final
		push    7336AEh
		ret
	}
}

void MixSets::VehFlipDamage_Process_Damage(CPed* ped)
{
	if (ped->IsPlayer())
	{
		ped->m_fHealth -= (MixSets::G_VehFlipDamage * CTimer::ms_fTimeStep) * 50.0f;
	}
	else {
		ped->m_fHealth -= (MixSets::G_VehFlipDamage * CTimer::ms_fTimeStep);
	}
}


void MixSets::VehFlipDamage_Process(CVehicle* veh)
{
	if (veh)
	{
		if (veh->m_pDriver)
		{
			MixSets::VehFlipDamage_Process_Damage(veh->m_pDriver);
		}
		if (veh->m_nNumPassengers > 0)
		{
			for (int i = 0; i < 8; ++i)
			{
				if (veh->m_apPassengers[i] != nullptr) MixSets::VehFlipDamage_Process_Damage(veh->m_apPassengers[i]);
			}
		}
	}
}

void __fastcall PreRender_AddSingleWheelParticles_FixDouble(CVehicle* _this, int a, int wheelState, int a3, float a4, float a5, CColPoint* colPoint, CVector* from, int id, signed int wheelId, int skidMarkType, bool *_bloodState, char flags)
{
	_this->AddSingleWheelParticles(wheelState, a3, a4, a5, colPoint, from, id, wheelId, skidMarkType, _bloodState, flags);

	//1 = rear left
	//3 = rear right
	//5 = rear m left
	//6 = rear m right
	if (_this->m_pHandlingData->m_bDoubleRwheels && (wheelId == 1 || wheelId == 3 || wheelId == 5 || wheelId == 6))
	{
		CColPoint *colPoint2 = new CColPoint(*colPoint);
		float distance = 0.45f;

		bool left = (wheelId == 3 || wheelId == 6);

		if (MixSets::pVehFuncs_Ext_GetDoubleWheelOffset != NULL)
		{
			distance = (MixSets::pVehFuncs_Ext_GetDoubleWheelOffset)(_this, (int)left);
		}

		if (left)
		{
			distance *= -1.0f;
		}

		CVector pos1;
		pos1.x = from->x;
		pos1.y = from->y;
		pos1.z = from->z;

		CMatrixLink* matrix = &_this->GetMatrix();

		pos1.x = matrix->right.x * distance;
		pos1.y = matrix->right.y * distance;
		pos1.z = matrix->right.z * distance;

		colPoint2->m_vecPoint.x = pos1.x;
		colPoint2->m_vecPoint.y = pos1.y;
		colPoint2->m_vecPoint.z = pos1.z;

		pos1.x += from->x;
		pos1.y += from->y;
		pos1.z += from->z;

		colPoint2->m_vecPoint.x += colPoint->m_vecPoint.x;
		colPoint2->m_vecPoint.y += colPoint->m_vecPoint.y;
		colPoint2->m_vecPoint.z += colPoint->m_vecPoint.z;

		_this->AddSingleWheelParticles(wheelState, a3, a4, a5, colPoint2, &pos1, id, wheelId + 69696969, skidMarkType, _bloodState, flags);
	}
}

void __declspec(naked) VehFlipDamage_ASM()
{
	_asm
	{
		fstp st(0)

		push esi
		call MixSets::VehFlipDamage_Process
		add esp, 4 // params

		retn
	}
}

void __declspec(naked) VehFlipDamage_Player_ASM()
{
	_asm
	{
		fstp st(0)

		push ecx
		call MixSets::VehFlipDamage_Process
		add esp, 4 // params

		retn
	}
}

void __declspec(naked) BrakeReverseFix_ASM()
{
	__asm
	{
		push   eax
		fld    dword ptr[esi + 0x49C]
		mov    edx, 0x00858B50
		fcomp  dword ptr[edx]
		fnstsw ax
		test   ah, 0x44
		jp     do_stuff
		//0x00B734A4 for vanilla
		//0x00B73492 for iv controls
		mov    edx, MixSets::BrakeReverseFix_Pad1Brake
		mov    eax, dword ptr[edx]
		test   ax, ax
		jne    dont_do_stuff

		do_stuff :
		mov    dword ptr[esi + 0x4A0], 0
		pop    eax
		mov    dword ptr[esi + 0x49C], eax
		ret

		dont_do_stuff :
		pop    eax
		ret
	}
}

void __declspec(naked) SirenOnWithoutDriver_ASM()
{
	__asm
	{
		cmp[esi + 0x328], 0
		jz back

		mov eax, 0x004EF850
		call eax

		mov[esi + 0x17C], ebx

		back :
		mov eax, 0x004F9DAF
			jmp eax
	}
}

void __declspec(naked) NoPauseWhenMinimize_AllowMouseMovement_ASM()
{
	__asm
	{
		mov MixSets::_EAX, eax
		mov eax, dword ptr ds : [0x8D621C]
		cmp eax, 0
		jne label1
		mov eax, MixSets::_EAX
		ret

		label1 :
		mov eax, MixSets::_EAX
			mov MixSets::_EAX, 0x7453F0
			jmp MixSets::_EAX
	}
}

void MixSets::asm_fmul(float f)
{
	__asm {fmul f}
}
