/*
 * The store's two halves (inside the engine; a game uses store_* from tough.h). store.c keeps what the game
 * asks for: the products, their prices, what the player owns and what is still to be handed out. A shop talks
 * to the real thing: store_play.c to Google Play (Android), store_try.c to nothing or a pretend shop (a computer).
 * Both are built into an archive, so a game that never calls store_* links neither.
 */
#ifndef TOUGH_STORE_H
#define TOUGH_STORE_H

/* store.c asks the shop (from the game's thread, never while holding its own lock) */
void shop_open(const char *products);               /* "id kind\n" for each; the shop answers with store_got_* */
void shop_buy(const char *id);
void shop_consume(const char *token);               /* a used-up purchase was handed out: it may be sold again */
void shop_poll(void);                               /* a moment of the game's thread, for a shop with no thread of its own */
extern const char *const shop_memory;               /* the file where what the player owns is remembered; 0: none */

/* the shop tells store.c (from any thread) */
void store_got_ready(int state);                    /* 1 open, -1 there is none */
void store_got_price(const char *id, const char *price);
void store_got_list(int phase);                     /* 0 the full list of purchases begins, 1 it is complete, -1 it
                                                     * could not be had (what is known stays) */
void store_got_purchase(const char *id, const char *token, int state, int quantity);   /* state 1 paid, 2 to be paid */
void store_got_result(int result);                  /* STORE_BOUGHT ... */
void store_got_consumed(const char *token);

#endif
