/* SPDX-License-Identifier: GPL-3.0-or-later
 * From PS5_RetroArch (tooling/ps5-stubs/audio_in_link_stub.c). For the link only:
 * it names the calls of libSceAudioIn that the SDK has no stub for, and is never
 * packed or run on the console.
 */
int sceAudioInInit(void)
{
    return -1;
}
int sceAudioInOpen(int user, int type, int index, unsigned len, unsigned rate, unsigned param)
{
    (void)user;
    (void)type;
    (void)index;
    (void)len;
    (void)rate;
    (void)param;
    return -1;
}
int sceAudioInInput(int handle, void *dest)
{
    (void)handle;
    (void)dest;
    return -1;
}
int sceAudioInClose(int handle)
{
    (void)handle;
    return -1;
}
int sceAudioInGetSilentState(int handle)
{
    (void)handle;
    return -1;
}
