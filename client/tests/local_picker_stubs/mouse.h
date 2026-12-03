#ifndef SEE64YOU_LOCAL_PICKER_MOUSE_TEST_H
#define SEE64YOU_LOCAL_PICKER_MOUSE_TEST_H

#define MOUSE_ERR_OK 0u
#define MOUSE_BTN_LEFT 0x10u

struct mouse_info {
    struct { int x, y; } pos;
    unsigned char buttons;
};

extern const unsigned char mouse_def_callbacks;
extern const unsigned char mouse_static_stddrv[];
unsigned char mouse_install(const unsigned char* callbacks, void* driver);
unsigned char mouse_uninstall(void);
void mouse_info(struct mouse_info* output);
void mouse_show(void);

#endif
