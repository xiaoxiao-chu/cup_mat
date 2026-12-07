idf_component_register(SRCS "voice.c" "wav_reader.c" "pcm_convert.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common bsp_audio storage
                       EMBED_FILES "sounds/boot.wav" "sounds/beep.wav" "sounds/bell.wav")