#pragma once
// The guest addresses the runtime names, for each of World at War's two
// executables, the disc's: default_mp.xex (CoDMP.exe, the multiplayer, with
// WAW_TITLE_MP) and default.xex (CoD.exe, the campaign and Nazi Zombies).
//
// The runtime hooks the title's own functions by their address -- D3D9's
// present, the job system's laps, the menus' reads -- and reads a few of its
// globals. The two are the same engine built twice, and every function sits
// somewhere else in each. This table is the only place the runtime says which.
//
// A function entry is the bare hex address, without 0x, so the macros at the end
// can paste it onto sub_ / __imp__sub_ / 0x. A data entry is an ordinary
// constant. An entry that is not here has not been located, and the code that
// names it is compiled out under #ifdef. Addresses and field offsets are all
// there is of the game: none of its code or text.
#ifdef WAW_TITLE_MP

#define MW2_TITLE_NAME  "the multiplayer"
#define T_ENTRY_POINT   0x8238F5B0u          // the XEX header's ENTRY_POINT
// Its Xbox LIVE lobbies are Call of Duty 4's (kernel/xam.cpp): a Find Match
// search asked again, and the skill the host reads before it makes the teams
// ("Making balanced teams" for good without an answer; seen with two copies).
#define T_IW3_LIVE 1

// The campaign's entries below. Cbuf_AddText, Com_Printf and R_VideoSizes
// are the campaign's functions instruction for instruction, each matched
// once; Com_Error is again the function with the most callers (290) that
// leaves by longjmp.
#define T_Com_Error            8226E5A8
#define T_Cbuf_AddText         8226C540
#define T_Com_Printf           8226E120
#define T_R_VideoSizes         823E7FC0
// This executable's D3D9 is the link-time-optimised build (D3D9LTCG), as
// MW2's is: the arena wait has the timer's start inlined, as MW2's own
//, and the flip packet writer (sub_820DE988) reads 10900, the
// present interval, 11852, 10900, 10941.
#define T_D3D_Present          820DEEF8   // the one caller of VdSwap
#define T_D3D_ArenaWait        820D4EF0
#define T_Bink_Open               82457DB0   // 4120 bytes, as MW2's
#define T_Bink_DoFrame            824597A0   // 1432 bytes
#define T_Bink_NextFrame          82459D38   // 476 bytes

#define T_DEV_PresentInterval  13596u
#define T_DEV_ProgressBlock    10896u

// the kernel's data imports, found as the campaign's below
#define T_DATA_TimeStampBundlePtr 0x820007D0u
#define T_DATA_DebugMonitorPtr    0x82000940u
#define T_DATA_ModuleHandlePtr    0x820007ACu

// Not derived for this executable: the code that reads each checks for zero.
#define T_DATA_DeviceTable        0u
#define T_DATA_ClientStates       0u
#define T_CLIENT_STRIDE           0u
#define T_CLIENT_VALID            0u
#define T_CLIENT_ORIGIN           0u
#define T_CLIENT_ANGLES           0u

// Bots (bots.cpp, MW2_BOTS), as Call of Duty 4's block has them and found by
// reading this executable beside that one. The engine's test clients are whole here
// too: SV_AddTestClient is sub_82281F08, the one user of the connect line's
// format, which the script's addtestclient (sub_822395C8,
// from the function table at 82476498) calls. It tokenises the line into the
// server's argv, calls SV_DirectConnect with {type 0, IP 0, the port from a
// counter at 82F4B9D0}, finds the client by that address, sets its
// test-client flag (client+0xB561C), and calls SV_SendClientGameState and
// SV_ClientEnterWorld with an empty usercmd of 0x2C bytes. SV_BotUserMove
// (sub_82286D68, which reads the dvar sv_botsRandomInput at 84F33BD8) is the
// stock think for one client and SV_BotUserMoves the loop over those of
// address type 0, called first thing every server frame (sub_82287400).
#define T_SV_BotUserMoves       82286F48
#define T_SV_BotFrameBegin      822826E0   // what SV_BotUserMoves calls first
// (the address by value in r3:r4), `connect "<userinfo>"` in the server's
// argv ("Going from CS_FREE to CS_CONNECTED"). The userinfo's protocol must
// be 92 (cmpwi at 82281634, and the literal SV_AddTestClient formats).
#define T_SV_DirectConnect      822815B0
// The connect line's format: where it is, how long, and the SHA-256 that says it
// is the one bot_connect.h knows how to fill in. The text stays in the game.
#define T_DATA_BotConnectFormat      0x82040A30u
#define T_BOT_CONNECT_FORMAT_LENGTH  148u
#define T_BOT_CONNECT_FORMAT_SHA256  "9e649be94c86180005adc96ad7ddbecdcc900e17b7f85c3e900a42d7c7c44487"
#define T_SV_PROTOCOL             92u
#define T_SV_SendClientGameState 82280080  // (client): state 3; EXE_NEEDSTATS without the flag
#define T_SV_ClientThink        82280F38   // (client, usercmd*)
#define T_SV_ClientEnterWorld   82280598   // (client, usercmd*): state 4 and ClientBegin
#define T_SV_DropClient         8227FDE0   // (client, reason, tell); "Going to CS_ZOMBIE from %i for %s"
// (client, text, clientOK): the one caller of ClientCommand (sub_82211180).
#define T_SV_ExecuteClientCommand 82280C60
// This executable has the two the later games have: (text) into the server's
// argv, and the line taken off again.
#define T_SV_Cmd_TokenizeString 8226CE38
#define T_SV_Cmd_EndTokenizedString 8226CE58
// Cmd_MenuResponse_f (sub_82211070, ClientCommand's "mr") reads a menu's name
// with it: configstring 2180 + the index, 32 of them. It compares the server
// id with the dvar sv_serverid, registered at 82283EA4 into 84F33BC8.
#define T_SV_GetConfigstring    82283558   // (index, buffer, size)
#define T_CS_MENUS                0x884u
#define T_DATA_ServerIdDvar       0x84F33BC8u
// What the script's sightTracePassed (sub_822332A8, the function table at
// 82475EBC) reaches through sub_8221E168: (int* hit, start, end, pass0,
// pass1, mask, 0, 0), with no bounds; 0x3FF is no entity, and the mask is
// the script's when characters do not block (00801803).
#define T_SV_SightTrace         8228D980
#define T_SV_SIGHT_TRACE_NO_BOUNDS 1
#define T_ENTITYNUM_NONE          0x3FFu
// svs (82FF7C80, SV_AddTestClient's lis/addi): +0xB8004 time, +0xB8010 the
// clients. The count is the dvar sv_maxclients (the pointer at 82FF7C08).
#define T_DATA_Svs                0x82FF7C80u
#define T_SVS_TIME                0xB8004u
#define T_SVS_CLIENTS             0xB8010u
#define T_DATA_MaxClientsDvar     0x82FF7C08u
// A server client (0xB762C bytes): +0 state (0 free, 1 zombie, 2 connected,
// 3 primed, 4 active), +8 the delta message, +0x10 the netchan (its outgoing
// sequence first), +0x20 the address (type, IP, port at +8), +0x21324 the
// gentity, +0x21328 the name, +0xB561C the test-client flag.
#define T_SVCLIENT_SIZE           0xB762Cu
#define T_SVCLIENT_ACTIVE         4u
// The script's team setter (sub_82207230) refuses a client number above 24.
#define T_SV_MAX_CLIENTS          24
#define T_SVCLIENT_DELTA_MESSAGE  0x8u
#define T_SVCLIENT_NETCHAN        0x10u
#define T_SVCLIENT_ADDRESS        0x20u
#define T_SVCLIENT_GENTITY        0x21324u
#define T_SVCLIENT_TEST_CLIENT    0xB561Cu
// The first slot SV_DirectConnect offers a player who is not in the party and
// not invited (82281BE0; a dvar pointer, the integer at +12).
#define T_DATA_FirstPublicSlotDvar 0x82FF7C04u
#define T_DVAR_CURRENT            12u
// A gentity (0x330 bytes, the array at 82B9C230): +0x184 the gclient, +0x1D4
// health (the script's entity field table, 820349F0). A gclient (0x3C6C
// bytes): the player state first, then what the script's client fields read
// (the table at 82025B90, six words an entry, and its setters): +0x39AC the
// session state (0 playing), +0x39BC the killcam's archive time, +0x39C0
// score, +0x39C4 deaths, +0x39C8 kills, +0x3A80 the team, +0x3AB8 the name.
// The player state: +0x20 the origin (the script's setorigin, sub_8220A140),
// +0x7C the delta angles and +0x124 the view angles (SetClientViewAngle,
// sub_82207C38), +0x104 the weapon SV_BotUserMove copies into its usercmd;
// the view height follows the view angles as in Call of Duty 4.
#define T_GENTITY_CLIENT          0x184u
#define T_GENTITY_HEALTH          0x1D4u
#define T_GCLIENT_SESSION_STATE   0x39ACu
#define T_GCLIENT_ARCHIVE_TIME    0x39BCu
#define T_GCLIENT_TEAM            0x3A80u
#define T_GCLIENT_NAME            0x3AB8u
#define T_PS_ORIGIN               0x20u
// pm_flags: 0x800 while the controls are frozen (freezecontrols keeps its word at
// client + 0x3B24, and the end of every frame, sub_82206B88, sets the bit from it).
#define T_PS_PM_FLAGS             0xCu
#define T_PMF_FROZEN              0x800u
#define T_PS_DELTA_ANGLES         0x7Cu
#define T_PS_VIEW_ANGLES          0x124u
#define T_PS_VIEW_HEIGHT          0x134u
#define T_PS_WEAPON               0x104u
// What the script's giveMaxAmmo (sub_82209DA8, from the player method table
// at 82026628) does, as Call of Duty 4's: the player state's ammunition is a
// word for each ammunition type from +0x178, the type the word at +0x3F4 of
// the weapon's definition (the table at 824B6338); the weapon's model is a
// byte for each weapon from +0x11E4.
#define T_BG_AmmoMax            82144900   // (player state, weapon, 0)
#define T_G_AddAmmo             822185E0   // (gentity, weapon, model, rounds, fill the clip)
#define T_DATA_WeaponDefs         0x824B6338u
#define T_WEAPONDEF_AMMO_TYPE     0x3F4u
// What a weapon is: its class (0 to 3 the guns, 4 a pistol) and where it is kept
// (0 with the guns, 1 thrown, 2 an item, 3 the second mode of a gun).
#define T_WEAPONDEF_CLASS         0x148u
#define T_WEAPONDEF_INVENTORY     0x154u
#define T_WEAPON_CLASS_PISTOL     4u
// Which clip it loads from: the player state has a word for each from +0xA78, as
// it has one for each ammunition type from T_PS_AMMO.
#define T_WEAPONDEF_CLIP          0x3FCu
#define T_PS_CLIP                 0xA78u
#define T_DATA_WeaponLast         0x824B7538u   // the highest weapon number of the level
// (player state, weapon) -> whether the player has it: a bit for each weapon,
// eight words from +0xE78.
#define T_BG_HasWeapon          82141050
// (client number, weapon): tells the client's console to take it in hand. The
// script's switchToWeapon (sub_82209AB0) and setSpawnWeapon (sub_8220AC90) and a
// gun swapped for one on the ground all come here; only a console obeys.
#define T_G_SelectWeapon        8225D688
// Why a player's hands may be empty: the movement type (8 and above), the flags
// at +0xC (T_PS_PM_FLAGS), those at +0x10 (0x80: weapons switched off by a
// script) and those at +0xCC.
#define T_PS_PM_TYPE              0x4u
#define T_PS_WEAPON_FLAGS         0x10u
#define T_PS_ENTITY_FLAGS         0xCCu
#define T_PS_AMMO                 0x178u
#define T_PS_WEAPON_MODELS        0x11E4u
// The usercmd SV_BotUserMove fills (0x2C bytes): +0 the server time, +4 the
// buttons (it presses 1 and 0x28), +8 the angles as 16-bit values in a word
// each, +0x14 the weapon as a byte (one held is taken in hand, one not held is
// ignored, 0 puts the one in hand away; sub_82148120), +0x16 forward and +0x17 right as signed
// bytes.
#define T_USERCMD_SIZE            0x2Cu
#define T_USERCMD_BUTTONS         0x4u
#define T_USERCMD_ANGLES          0x8u
#define T_USERCMD_WEAPON          0x14u
#define T_USERCMD_WEAPON_SHIFT    24u
#define T_USERCMD_MOVE            0x16u

// The view turned by an angle (mouse_look.cpp), as the campaign's block
// below has it: AimAssist_UpdateGamePadInput is sub_821252A8, called by
// CL_GamepadMove (sub_821ADF78), the first client's aim assist state is at
// 8249E190 and its turn rates (sub_821245A0) read the Sensitivity option out
// of the settings of the controller the local client is on.
#define T_AimAssist_UpdateInput 821252A8   // (input, output)
#define T_AIM_INPUT_LOCAL_CLIENT  40u
#define T_DATA_AimAssistState     0x8249E190u
#define T_AIMASSIST_FOV_SCALE     96u
#define T_CL_ControllerOf       821B2848   // (local client) -> its controller, -1 for none
#define T_Gamepad_Settings      822D4EC0   // (controller) -> its settings, the Sensitivity option at +4

// Unlocks (iw3_unlock_all.cpp, MW2_UNLOCK_ALL), as Call of Duty 4's
// multiplayer has them: the one caller of the three operators, the stat read
// of `stat` (inlined in that caller here) and `statRangeAnyBitsSet`
// (sub_822900F8), and the users of "dvarint( %s ) = %i" and its two
// neighbours.
#define T_UI_RunOperator          82291A28   // 9912 bytes
#define T_UI_StatRead             822E5278   // (controller, index) -> value
#define T_UI_StatWrite            822E53D8   // (controller, index, value)
#define T_Stats_Init              822E6428   // (controller)
#define T_CG_ServerCommand        8218BA00
#define T_UI_OpDvarInt            8228F800   // (operand, result)
#define T_UI_OpDvarBool           8228F718

// The class slots a prestige opens (Custom 6 to 10). The menus' statements
// are run by sub_822941B8 (controller, statement {count, entries}, result),
// an entry {0, operator} or {1, type, value}. The match's script asks too:
// maps/mp/gametypes/_class.gsc's `self getstat( 2326 )`, the method the
// table at 0x82487F08 names "getstat", which reads the client's stat through
// sub_8227F8A8(client, index). The script's position is the first word of
// the frame the VM's state points at (+12), right behind the call: the
// method's two bytes, the call's opcode, `self` (0x0F) and before that the
// number as the script wrote it, opcode 0x06 and sixteen bits.
#define T_UI_RunStatement         822941B8   // (controller, statement, result)
#define T_Scr_GetStat             8223A470   // (the player's entity reference)
#define T_SV_GetClientStat        8227F8A8   // (client, index) -> value
#define T_DATA_ScrVmFrame         0x85BB3FA4u
// The lobby (waw_lobby.cpp). A Find Match lobby calls its players "Matched
// Player", without rank or icon, while they are fewer than the dvar
// party_matchedPlayerCount: sub_821CA468 sets the bit sub_821D1948 tests for
// the name (sub_821D2240) and the two columns beside it. The players online
// are a word the title fills from a file of Live's (sub_822E4860), -1 before
// it has one. The other two say what a match's script gives experience for.
// Pointers to dvars, the value at T_DVAR_CURRENT.
#define T_DATA_MatchedPlayerCountDvar 0x82704D9Cu
#define T_DATA_OnlineGameDvar     0x826D7FCCu
#define T_DATA_PrivateMatchDvar   0x852A28FCu
#define T_DATA_UiGameTypeDvar     0x84F993D4u
#define T_Snd_FindAlias          822B6168   // (name, seed) -> the entry it chooses of that name, 0 without a word where there is none
// A sound from its alias to XAudio (waw_pad_sounds.cpp). Each gets a voice made
// for it, whose number is reused. A packet is the data's address, then its size.
#define T_Snd_SetVoice           82371BE0   // (voice, request): the request's first word is the alias; fills the voice's record
#define T_Snd_MakeVoice          822D15C0   // (voice, channel, sample rate, channels) -> the XAudio source voice
#define T_Snd_SubmitLoaded       820EE070   // (source voice, packet)
#define T_Snd_SubmitStream       820EE148   // the same, for a file read as it plays
#define T_Snd_Volume             8236E4F8   // (the voice's record) -> what it is to be played at now, in f1
#define T_DATA_SndVoices         0x85BE73F8u
// The server's commands as the client received them, behind this pointer: the
// newest's number, the last one fetched to be carried out, and the texts, by
// the number's low bits. `f "text"` is a line of text: a key, and behind it
// each literal piece after a byte 0x15 and each further key after 0x14.
#define T_DATA_ClientLinkPtr     0x826D80E8u
#define T_LINK_CMD_NEWEST        0x20138u
#define T_LINK_CMD_FETCHED       0x2013Cu
#define T_LINK_CMDS              0x20140u
#define T_LINK_CMD_SIZE          1024u
#define T_LINK_CMD_COUNT         128
// The match as the server described it, behind this pointer: at +48 the game
// type's name, on every client. "dm" alone has no teams.
#define T_DATA_ClientMatchPtr    0x8267C34Cu
#define T_MATCH_GAME_TYPE        48u
// The client's own state, behind this pointer: the number the server knows it
// by at +0 (set as it starts, 82170EA0), and what it knows of the players.
#define T_DATA_ClientGamePtr     0x8267C36Cu
#define T_CG_PLAYERS             0xE368Cu
#define T_CG_PLAYER_SIZE         0x55Cu
#define T_CG_PLAYER_COUNT        24u
#define T_CG_PLAYER_NAME         12u       // text; the entry's first word is 0 where nobody is
#define T_SND_VOICE_SIZE         396
// (key) -> its text, 0 when there is none: where every lookup of a menu's
// "@" text ends (8229A580, 8228E718, 8228E758), at each draw.
#define T_SEH_FindText            8228E6C8
#define T_DATA_GameTypeDvar       0x82FF7C30u
#define T_DATA_PartyTeamBasedDvar 0x82704DA0u
#define T_DATA_PartyAutoTeamsDvar 0x82704DE8u
#define T_DATA_PartyMaxTeamDiffDvar 0x82724E14u   // -1 to 12, 1 at first
#define T_DATA_PartyMinPlayersDvar 0x82729DB0u   // 2 at first
// The lobby (g_lobbyData; the player's own party, g_partyData, is 826FFE00).
// Bits 0x3C of the state's byte: 4 waits, 8 makes teams, 16 a match begins, 32
// a pause. The words: a lobby is there, this copy hosts it (probably), and when
// its countdown ends, 0 for none.
#define T_DATA_Lobby              0x82724E28u
#define T_PARTY_STATE             17704u
#define T_PARTY_HOST              17612u
#define T_PARTY_ACTIVE            17624u
#define T_PARTY_COUNTDOWN         17688u
#define T_DATA_BoardsModeDvar     0x85208600u   // lb_gamemode: 0 none, 1 TDM, 2 DM, ...
#define T_DATA_PlayersOnline      0x85310DFCu
#define T_SCR_OP_UnsignedShort    0x06u
// The effects' budget (effect_limit.cpp), the campaign's below. D3D's
// D3DDevice_GetCounter (device, counter) -> f1, the jump to sub_820DC400 the
// title calls: counter 1 is D3DCOUNTER_FRAMESPERSECOND, the timebase's 50 MHz
// over the ticks between the last two swaps (device+21588 over +21576, set by
// sub_820DD058). The back end (sub_823F4810) asks it once a frame, and a
// 3600-frame average (sub_821BD5E8) is the only other caller.
#define T_D3D_GetCounter          820DD338
// (share in f1): the share of the effects' elements to leave out, 0 to 1,
// mixed a tenth into the share kept at T_DATA_EffectLimitShare; the elements'
// draw (sub_821FCBF0) leaves out those whose number is under it.
#define T_R_SetEffectLimit        821FEF60
#define T_DATA_EffectLimitShare   0x82B57084u
// What the last frame's query around the effects' draw list counted.
#define T_DATA_EffectLimitPixels  0x85DBB9D4u
// The job system (waw_job_wait.cpp), the campaign's below. The multiplayer's
// worker thread (sub_82413120) calls T_Job_WorkerLap for ever, as the
// campaign's (sub_8242CEA0) does, and its 27 queues are the same: the two
// functions below are the campaign's sub_8242CBD8 and sub_8242CF40, each the
// only function of the multiplayer's with the same instructions, and the
// queues' base is where the lap and T_Job_Add both put it (0x85FF0000 less
// 17152; the campaign's is 0x84E72880).
#define T_Job_WorkerLap        82412E58
#define T_Job_Add              824131C0
// T_Job_Help is the campaign's sub_8242CCA8 (the wait for jobs, below): sub_82412F28 here, the only function with the same
// instructions and the same 288 bytes (tools/find_in_title.py's signature, over the two images).
#define T_Job_Help             82412F28
#define T_JOB_QUEUES           0x85FEBD00u
#define T_JOB_QUEUE_COUNT      27u
#define T_JOB_QUEUE_BYTES      128u
#define T_JOB_QUEUE_READY      16u

#else

// The multiplayer's 8228E6C8, instruction for instruction.
#define T_SEH_FindText            8224A828

#define MW2_TITLE_NAME  "the campaign"
#define T_ENTRY_POINT   0x82384158u          // the XEX header's ENTRY_POINT
// Cooperative and Nazi Zombies are this executable's, with Xbox LIVE and
// System Link menus of their own: it has a network link when an online
// service started (kernel/net.cpp), and its lobbies are the multiplayer's.
#define T_COOP_ONLINE 1
#define T_IW3_LIVE 1

// the engine
// The function with the most callers (341) that leaves by longjmp; (code,
// format, ...) as Call of Duty 4's: r5 to r10 are the variadic arguments it
// stores first.
#define T_Com_Error            8223AB88
// (localClientNum, text), with the "p<digit> " client prefix parse (the byte
// compares against 112, 80, 48 and 32); found from the start-up function
// (sub_8223CC68) that queues "exec default.cfg" through it.
#define T_Cbuf_AddText         82238978
// (channel, format, ...): MW2's own instruction for instruction
// (tools/port_hooks.py: one match, 124 bytes).
#define T_Com_Printf           8223A6B8
// The one caller of XGetVideoMode, MW2's own with the wide-screen
// test moved: the hi-def flag at +1, a 1024x600 scene at +8 and a 1280x720
// frame at +16 of the structure in r3 (render_size.cpp).
#define T_R_VideoSizes         823F9088

// the D3D9 library (XDK 7645), not the link-time-optimised build in this
// executable. The one caller of VdSwap.
#define T_D3D_Present          8235E6D8
// (device, position, sequence): the first load is [device+10896] and the
// compares are MW2's own; the timer it starts and stops around
// the wait is a call here (sub_82362FE0, sub_82363010).
#define T_D3D_ArenaWait        82354460
// (query): D3DQuery::GetData (sub_823644D0) with D3DGETDATA_FLUSH and four
// bytes, again and again with a Sleep(0) between until it stops answering
// "not yet". The back end waits here for a view's occlusion count in the
// middle of a frame; found in a two-player split screen of Nazi Zombies,
// which stood here for good as the level began (a single view never came).
#define T_D3D_QueryWait        82405778
// The effects' budget (effect_limit.cpp), as in the multiplayer: the
// back end is sub_82406C70, the average's function sub_82145560, the
// elements' share is read in the same way.
#define T_D3D_GetCounter       8235AFD0
#define T_R_SetEffectLimit     82170908
#define T_DATA_EffectLimitShare   0x828D5854u
#define T_DATA_EffectLimitPixels  0x84C37754u
// The job system (waw_job_wait.cpp). A worker thread (sub_8242CEA0) calls
// T_Job_WorkerLap for ever: it clears the workers' event (sub_822410A8,
// NtClearEvent) and takes what the 27 queues hold (sub_8242C870) until a
// pass over them finds nothing, and never waits. T_Job_Add (queue, entry)
// is the one function that puts an entry in a queue: it counts it in at the
// queue's +16, which is what a lap reads. The queues are 128 bytes each.
#define T_Job_WorkerLap        8242CBD8
#define T_Job_Add              8242CF40
// T_Job_Help (predicate): the wait a thread makes for jobs it needs done. sub_8242CDC8 (the multiplayer's sub_82413048)
// calls it for ever, between two looks at the predicate it was given; it clears the workers' event (sub_822410A8), takes
// what the queues hold the way a lap does and answers whether the predicate is met. No call of that loop waits, sleeps or
// yields, so the thread is in it for as long as the jobs it waits for are not done.
#define T_Job_Help             8242CCA8
#define T_JOB_QUEUES           0x84E72880u
#define T_JOB_QUEUE_COUNT      27u
#define T_JOB_QUEUE_BYTES      128u
#define T_JOB_QUEUE_READY      16u
// Bink 1, linked in (the BINK section): MW2's three functions, each matched
// once with MW2's size (tools/port_hooks.py).
#define T_Bink_Open               824719B0   // 4120 bytes
#define T_Bink_DoFrame            824733A0   // 1432 bytes
#define T_Bink_NextFrame          82473938   // 476 bytes
// The device structure, from the flip packet writer (sub_8235E1E8), which reads 10900, the present interval, 11852,
// 10900, 10941.
#define T_DEV_PresentInterval  13596u   // D3DRS_PRESENTINTERVAL, where MW2 has it
#define T_DEV_ProgressBlock    10896u   // the arena progress block, where MW2 has it
// SaveMemory's commit, (save handle), as Advanced Warfare's: a handle whose
// state (+0x100A0) is 4, waiting, becomes the committed one (5) and
// EXE_CHECKPOINT_REACHED is printed; it answers 1, or 0 for any other state.
// Reached from the script's CommitSave (sub_821DE090 through sub_821CBC18)
// and from a request with flag 2 (sub_82213280, which falls into it).
// `savegame_lastcommit` (sub_822472B0, registered in sub_822472F8) writes the
// committed save: sub_82213168, then sub_82212438 the package and the file
// (checkpoint_save.cpp).
#define T_SaveMemory_Commit    82213020
// What finishes a queued save request, (request, save handle): flag 2 of the
// request's word at +392 commits it and flag 4 writes it to the device
// (sub_821CBA60). The script's SaveGame and SaveGameNoCommit give 2 and 1; a
// level's start gives 6 ("Start Level Save", sub_822BFCB8), the one write
// the title makes itself outside Save and Quit.
#define T_G_FinishSaveRequest  821CE648
#define T_SAVE_REQUEST_FLAGS   392u
#define T_SAVE_REQUEST_WRITE   4u
// Nazi Zombies commits a save too as a match begins
// ("autosave\nazi_zombie_prototype-zombie_start", AUTOSAVE_LEVELSTART).
// Written as it was committed, it took the place of the campaign's
// checkpoint, the one file on the device, which Resume Game loads; unhooked,
// a match wrote nothing. A request whose name begins so stays in memory.
#define T_SAVE_NAME_KEPT_IN_MEMORY "autosave\\nazi_zombie"
// A save is made in two halves, and the file holds both. The server's (the
// game's state: entities, scripts) is put in the save's first buffer by the
// request itself (sub_821CE550). The client's (the effects, the HUD and the
// rest it keeps) is put in the second buffer by the client's own frame
// (sub_8212C8A8 calls sub_822C5950 when the server's command to save has
// reached it, a frame or more after the request): it plays the client's
// state into the buffer at +0x8050 of the newest save (sub_82212518 while
// sv_running), puts that length in the save's header and sets the byte at
// +0x10500, which stays set until the next save in the object begins
// (sub_822127A0 clears it). A request that writes (flag 4) waits for the
// byte (sub_821CBAD0 writes a pending save once it is set); the write of
// `savegame_lastcommit` (sub_822472B0, sub_82213168) does not look. A script's
// SaveGame commits in the call that finishes the request, before the client's
// half is made, and on the console the command comes much later (Save and
// Quit); written the moment the commit was told, the file had a second
// buffer of 4 bytes and a header that gave its length as 0, which the title
// cannot read back: it asks for the 0 bytes and takes the answer "nothing
// read" for a failed device (sub_822AD2A0, GAME_SAVE_UNABLE_TO_READ_FROM_DEVICE
// from sub_82212180, called by the loader sub_82212C88).
#define T_CL_SaveClientPart    822C5950
#define T_SAVE_CLIENT_PART_DONE 0x10500u
// The file the loader (sub_82212C88) takes: a header of 1112 bytes (its first
// word the version, 294) then the two buffers, each read whole, in the
// lengths the header gives at +1104 and +1108 (at most 0x140000 and
// 0x100000 bytes; a length of 0 is a read of 0 bytes, which fails). Its
// package is `savegame.svg`, and so is the file in it.
#define T_SAVE_FILE_NAME       "savegame.svg"
#define T_SAVE_FILE_VERSION    294u
#define T_SAVE_FILE_HEADER     1112u
#define T_SAVE_FILE_LENGTH_A   1104u
#define T_SAVE_FILE_LENGTH_B   1108u
#define T_SAVE_FILE_MAX_A      0x140000u
#define T_SAVE_FILE_MAX_B      0x100000u

// the kernel's data imports: the image's own import records, found by their
// (library, ordinal) words 0x000100AD, 0x00010059 and 0x00010193, each present once
#define T_DATA_TimeStampBundlePtr 0x820007D8u   // the KeTimeStampBundle import record
#define T_DATA_DebugMonitorPtr    0x82000948u   // the KeDebugMonitorData import record
#define T_DATA_ModuleHandlePtr    0x820007B4u   // the XexExecutableModuleHandle import record

// Not derived for this title: the code that reads each of these checks for zero.
#define T_DATA_DeviceTable        0u
#define T_DATA_ClientStates       0u
#define T_CLIENT_STRIDE           0u
#define T_CLIENT_VALID            0u
#define T_CLIENT_ORIGIN           0u
#define T_CLIENT_ANGLES           0u

// ---- the view turned by an angle (mouse_look.cpp) ----
// As Call of Duty 4's block has it, in the next branch of the same engine:
// AimAssist_UpdateGamePadInput (sub_820D24D0, called by CL_GamepadMove,
// sub_822C8CF0) has the same input (the pitch at +4, the yaw at +16 and the
// local client at +40) and output (the pitch at +0, the yaw at +4). Found by
// its shape, as no run of Call of Duty 4's instructions matches it: the two
// floats copied from the input to the output, the local client times 3644
// (Call of Duty 4: 3636) into the aim assist states at 824BDA10, and five
// functions called after it with (input, output). The first of them
// (sub_820D17A8) is the turn rates: it blends the hip's and the sight's by
// how far the sight is up (+104), multiplies the result by the zoom factor
// at +96 and by the Sensitivity option, which it reads out of the settings
// of the controller the local client is on (the two functions below).
#define T_AimAssist_UpdateInput 820D24D0   // (input, output)
#define T_AIM_INPUT_LOCAL_CLIENT  40u
#define T_DATA_AimAssistState     0x824BDA10u
#define T_AIMASSIST_FOV_SCALE     96u
#define T_CL_ControllerOf       822CB610   // (local client) -> its controller, -1 for none
#define T_Gamepad_Settings      82294C68   // (controller) -> its settings, the Sensitivity option at +4

// Unlocks (iw3_unlock_all.cpp, MW2_UNLOCK_ALL): the menus' operators as the
// multiplayer's block has them, found the same way; the co-op lobbies read
// the stats. T_Dvar_GetIntByName is what the menus' own code asks
// "mis_01" and "mis_01_unlock" through (nine places: an entry is locked while
// the first is under the second), and T_DATA_MissionUnlockName is the second
// name's one copy in the image, which those nine pass.
#define T_UI_RunOperator          8224D848   // 8916 bytes
#define T_UI_StatRead             822A41F0   // (controller, index) -> value
#define T_UI_StatWrite            822A4350   // (controller, index, value)
#define T_Stats_Init              822A52D8   // (controller)
#define T_CG_ServerCommand        82124AE0
#define T_UI_OpDvarInt            8224BA30   // (operand, result)
#define T_UI_OpDvarBool           8224B948
#define T_Dvar_GetIntByName       82275618   // (name) -> value
#define T_DATA_MissionUnlockName  0x82032CD8u

#endif

// The device offsets of MW2's D3D9 (docs/d3d9-seam.md); MW3's block above has its own.
#ifndef T_DEV_PresentInterval
#define T_DEV_PresentInterval  13596u
#endif
#ifndef T_DEV_ProgressBlock
#define T_DEV_ProgressBlock    10896u
#endif

// The title id the console's Live knows the disc by (the XEX header's), which
// XNetLogonGetTitleID answers and the Live storage paths carry; the low half
// of the title's protocol number (network_version.cpp), which the online
// service tells copies apart by; and the four letters that mark what this
// build's copies send each other, so another title's copies on the same
// network or relay are not heard.
#define T_TITLE_ID             0x4156081Cu
#define T_NET_TAG              "WAW"
#define T_NET_NAME             "wawrecomp"
#ifndef T_PROTOCOL_LOW
#define T_PROTOCOL_LOW         136u
#endif

// The title's hold on the console's hardware thread 1, where it has one
// (processor_share.h).
#ifndef T_DATA_Processor1Free
#define T_DATA_Processor1Free  0u
#endif

// The console's processors, as XSetThreadProcessor numbers them, whose
// threads are held to the performance cores; a thread the title puts on
// another may also run on the efficiency cores. Every processor, unless the
// title has more threads busy at once than a phone has performance cores.
// Advanced Warfare has six: the main thread on 0, the renderer's backend on 3
// and the server on 5 make a frame in turn, and the job workers on 1, 2 and 4
// take what they are handed. All six on the AYN Thor's four performance
// cores, with the command recorder, left those cores 97% busy and the three
// efficiency cores 26%, each thread ready to run and waiting for a core a
// quarter to a half of the time: 107 frames a second in Fusion's landing,
// 115 with the workers let onto the other three. Black Ops III lays its
// threads out the same way (Main 0, 2_Backend 3, 3_Server 5, JQ Workers 1, 2
// and 4; its streaming, database, sound and network threads on 4).
#define T_FRAME_PROCESSORS     0b111111u

// Whether a wait with no time to wait that finds nothing yields the
// processor (kernel/objects.cpp): 0 not, 1 yields, 2 yields as
// NtYieldExecution does (kernel::Yield, which sleeps where the thread is
// spinning). Black Ops III's main thread, server and job workers wait for
// one another by polling an event between jobs (sub_826B4448's loop over
// sub_826662B8, WaitForSingleObject(h, 0)), so on a phone with four
// performance cores they held cores the threads with work were ready for;
// with the polls sleeping as well, Shadows of Evil on an AYN Thor kept its
// 101 to 104 frames a second and its slowest hundredth of frames came at 60
// to 62 against 53 to 54.
#define T_POLL_YIELD           0

// How long a guest thread that keeps yielding sleeps in place of each yield
// after the first, in microseconds (kernel::Yield in kernel/objects.cpp);
// 0 yields every time. Black Ops III's job workers spin on SwitchToThread
// while the queued jobs are other workers' to take. On a phone only: a
// sleep on Windows is a millisecond or more, and Black Ops III's multiplayer
// came at 92.5 frames a second there with it against 101.7 without, where
// Shadows of Evil came at 99 to 102 on an AYN Thor with it against 92 to 95
// without.
#define T_YIELD_SLEEP_US       0

// The same two, and two more, for the titles whose busy waits were measured
// on one class of device only: a Mali of one or two shader cores, which is
// the K56 (Unisoc T620: two Cortex-A75 and six Cortex-A55, a Mali-G57 of one
// core) the K56 contest of December 2026 ran on (waits::SmallDevice,
// busy_waits.h). A sleep in place of a spin is not the same wait: the
// thread comes back up to the sleep's length, and the kernel's timer slack,
// after what it waited for came, where the spin saw it at once -- a gain
// where the threads outnumber the fast cores and a loss where they do not
// (Black Ops III above, on Windows). So these are on there and nowhere
// else until another device has been measured; MW2_POLL_YIELD,
// MW2_YIELD_SLEEP_US, MW2_SLEEP0_YIELD and MW2_JQ_WAIT_US say otherwise on
// any device (docs/switches.md).
//
// Black Ops: its render back end waits for an occlusion query's count by
// D3DQuery's GetData and Sleep(0) in a loop (the campaign's sub_82591630,
// the multiplayer's sub_825F33B0), its main thread and server by polling
// an event, as Black Ops III's do, and a job worker that pops nothing
// yields (SwitchToThread, sub_824CFF58, at the end of T_JQ_PopBatch and of
// the worker's own wait). On a K56 the three took 77 to 88% of a core each,
// the processor was 95% busy, and Operation 40 came at 16.4 to 17.0 frames
// a second; with the polls and the yields sleeping they took 13 to 35%, the
// processor was 77% busy and the chip's frame went from 58 ms to 54.5: 18.3
// frames a second (the contest's entry c3, its own runs).
// Black Ops II is built as Black Ops' variant (BO1_TITLE beside BO2_TITLE),
// but its waits are its own engine's and were read and measured on no
// device: it keeps every device's default in this and the two below, and
// the switches named above try Black Ops' values on it.
#define T_SMALL_POLL_YIELD     T_POLL_YIELD

// Call of Duty 4 as well: at every frame its back end reads the count of
// the occlusion query it issued two frames before and, until that count is
// there, goes round D3DQuery's GetData and Sleep(0) (the multiplayer's
// sub_8213F9C0: the loop at 8213FAAC over sub_820ACA78 and sub_82101E70;
// the campaign's sub_82108830, the same 131 instructions) -- the wait that
// keeps it no more than two frames ahead of the graphics chip, and on a
// K56, whose chip is what the frames wait for, 83% of a core for that one
// thread in a match and 78% in the campaign's The Bog ("guest thread 3"),
// on a phone that slows its fast cores and then its graphics chip as it
// warms.
#define T_SMALL_YIELD_SLEEP_US T_YIELD_SLEEP_US

// Whether a Sleep(0) is a yield of that kind (KeDelayExecutionThread for
// no time, kernel/misc.cpp): in the titles whose every `Sleep(0)` was read.
// Each is a loop that waits for another thread or the graphics chip, none
// is in a sound, input or network routine. Call of Duty 4 has four, the
// same in both executables (the multiplayer's addresses): the occlusion
// query's above; two in sub_8215B6A0, for a count to reach four and for an
// event; one in sub_821B2F70, while an overlapped call of the system's is
// still pending (997). Black Ops has three: the query's (sub_82591630),
// the pending call's (sub_823C0B00) and the retry of a compare-and-swap in
// its job system (sub_82543920). Where the sleep is 0 a Sleep(0) is the
// plain yield it always was, whatever this says. Black Ops III is not
// among them: its yields sleep on every phone, and what its Sleep(0) loops
// are has not been read.
#define T_SLEEP0_YIELDS        0

// How long a job worker sleeps once a lap round the batches it can do
// nothing for (jq_wait.cpp), in microseconds; 0 never, as on the console,
// where each worker has a hardware thread to itself. On the measured class
// of device only (MW2_JQ_WAIT_US says otherwise).
#define T_JQ_WAIT_US           0
#define T_SMALL_JQ_WAIT_US     T_JQ_WAIT_US

// Whether a thread that kicks the XMA decoder is given Android's audio
// priority (apu/xma.cpp), as the mixer's own thread is: 1 or 0. In most
// titles the decoder is kicked from XAudio2's own threads, which the mixer's
// callback waits for and which do little else, and that is what the raise is
// for. A title whose job system kicks it from the threads that make its frame
// has every one of them raised above the ring consumer and the command
// recorder, which run at the game thread's priority and which the frame
// waits for: they were left ready to run and not run for a tenth of a
// second at a time (docs/audio.md has what was measured). MW2_XMA_RAISE says
// otherwise.
#ifndef T_XMA_KICK_RAISES
#define T_XMA_KICK_RAISES      1
#endif

// Whether an event's set lets go the threads that wait for it at the set
// itself, as the console's kernel does, or leaves them to look at the event
// when they next run, which loses the set on them where a reset follows
// before they have (kernel/objects.cpp, Event::Set): 1 or 0, which a title
// says in its own block. Off for the titles that shipped before it: each
// was brought up and tuned without it, and with it on the threads that
// slept through such a set run (a title's worker threads, where its engine
// wakes them with a set and a reset), which wants each title measured.
// MW2_SET_LETS_GO=1 tries it on any of them, and the end of the run says
// how many waits it ended and for which events.
#ifndef T_SET_LETS_GO
#define T_SET_LETS_GO          0
#endif

// Whether a draw's vertex index offset (VGT_INDX_OFFSET, gpu::IndexOffset) is
// added to its vertices, as the chip adds it (vk::vertex_window): 1 or 0,
// which a title says in its own block. On for a title brought up drawing by
// it, whose meshes count their indices from their own first vertex in a
// shared buffer. Off for the titles that shipped before it: the published
// build (android 8b9942e3) never read the register, and each of them was
// brought up, released and judged drawing its few offset draws (D3D's own
// point that rasterises nothing, the image pool's block copies, Black Ops
// III's and Modern Warfare 2's draws without indices at offsets up to 65,534
// and 131,068) from the buffer's first vertices. With it on (next-update
// 5ea60979) an Adreno 650 under Turnip took a GPU hang in Black Ops III's
// Shadows of Evil and a GPU page fault in its multiplayer, the published
// build neither in as many runs (GateNextFlip, 9 December 2026): off until
// each shipped title is measured with it. Off, a draw's path is the
// published build's. MW2_INDEX_OFFSET=1 or 0 says otherwise for any title.
#ifndef T_INDEX_OFFSET
#define T_INDEX_OFFSET         0
#endif

// How long a job worker with nothing to take keeps going round its queues
// before it waits for an entry to be added, in microseconds; 0 never waits,
// as on the console, where each worker has a hardware thread to itself
// (waw_job_wait.cpp; MW2_JOB_IDLE_WAIT_US says otherwise). On a phone only,
// where the title's threads outnumber the fast cores, and in the campaign's
// executable, where it was measured: the multiplayer's workers go round as
// they did (each took 74% of a core in a match in front on an AYN Thor) and
// are stopped only while the game is held (the lap's first line).
#define T_JOB_IDLE_WAIT_US     0

// The macros that turn a table entry into the symbols the recompiled code uses.
// MW2_CAT expands its arguments before pasting, so GUEST_FUNC(T_D3D_Present)
// is another function in each of the two programs.
#define MW2_CAT_(a, b) a##b
#define MW2_CAT(a, b) MW2_CAT_(a, b)
#define MW2_STR_(x) #x
#define MW2_STR(x) MW2_STR_(x)
#define GUEST_ADDR(name) MW2_CAT(0x, name)            // its guest address
#define GUEST_NAME(name) "sub_" MW2_STR(name)         // its name, for a log line
#define GUEST_FUNC(name) MW2_CAT(sub_, name)          // the recompiled function
#define GUEST_ORIG(name) MW2_CAT(__imp__sub_, name)   // the original, once the function is hooked
// Declares an original that is called without its function being hooked here.
#define GUEST_ORIGINAL(name) PPC_FUNC_IMPL(GUEST_ORIG(name))
// Declares the original and opens the hook's definition: GUEST_HOOK(T_x) { ... }
#define GUEST_HOOK(name) GUEST_ORIGINAL(name); PPC_FUNC(GUEST_FUNC(name))
