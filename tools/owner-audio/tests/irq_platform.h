/* Test-only Linux API model. Production builds never include this header. */
#ifndef OWNER_IRQ_TEST_PLATFORM_H
#define OWNER_IRQ_TEST_PLATFORM_H
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <pthread.h>
#include <errno.h>
#include <assert.h>
typedef struct { pthread_mutex_t native; } spinlock_t;
typedef spinlock_t raw_spinlock_t;
struct mutex { pthread_mutex_t native; };
extern __thread unsigned int owner_test_spin_depth, owner_test_control_depth;
static inline void spin_lock_init(spinlock_t *l) { assert(!pthread_mutex_init(&l->native,0)); }
static inline void test_spin_lock(spinlock_t *l) { assert(!pthread_mutex_lock(&l->native));++owner_test_spin_depth; }
static inline void test_spin_unlock(spinlock_t *l) { assert(owner_test_spin_depth);--owner_test_spin_depth;assert(!pthread_mutex_unlock(&l->native)); }
#define spin_lock_irqsave(l,f) do { (f)=0;test_spin_lock(l); } while(0)
#define spin_unlock_irqrestore(l,f) do { (void)(f);test_spin_unlock(l); } while(0)
#define raw_spin_lock_irqsave(l,f) spin_lock_irqsave(l,f)
#define raw_spin_unlock_irqrestore(l,f) spin_unlock_irqrestore(l,f)
static inline void mutex_init(struct mutex *m) { assert(!pthread_mutex_init(&m->native,0)); }
static inline void mutex_lock(struct mutex *m) { assert(!owner_test_spin_depth);assert(!pthread_mutex_lock(&m->native));++owner_test_control_depth; }
static inline void mutex_unlock(struct mutex *m) { assert(owner_test_control_depth);--owner_test_control_depth;assert(!pthread_mutex_unlock(&m->native)); }
struct irq_data;
struct irq_chip { void (*irq_bus_lock)(struct irq_data *); void (*irq_bus_sync_unlock)(struct irq_data *); };
struct irq_data { struct irq_chip *chip;unsigned int disabled, irq; };
struct irq_desc { struct irq_data irq_data;unsigned int depth;raw_spinlock_t lock; };
static inline int irqd_irq_disabled(struct irq_data *d) { return d->disabled; }
typedef int irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int,void *);
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define IRQF_NO_THREAD 0x10000
struct irq_desc *irq_to_desc(unsigned int irq);
int request_irq(unsigned int irq,irq_handler_t handler,unsigned long flags,const char *name,void *context);
void free_irq(unsigned int irq,void *context);
void disable_irq_nosync(unsigned int irq);
void enable_irq(unsigned int irq);
void synchronize_irq(unsigned int irq);
#endif
