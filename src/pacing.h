// Lets the game read the mouse as late as possible.
//
// When the processor is the limit, finished work piles up between the thread that simulates and the one that
// draws, and every frame shows an old mouse movement. NVIDIA Reflex doesn't see that, it only empties the queue
// of the graphics card. So the simulating thread waits here before it reads the mouse. The wait grows
// until the drawing thread has to wait for work, and then shrinks.
#pragma once

void pacing_wait_before_mouse();   // on the thread that reads the mouse
void pacing_before_present();      // on the drawing thread, together with the next one
void pacing_frame_shown(double frame_ms);
void pacing_reset();
float pacing_wait_ms();
float pacing_idle_ms();            // how long the drawing thread waits for work in a frame
