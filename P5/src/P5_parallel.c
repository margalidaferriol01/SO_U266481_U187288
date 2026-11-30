#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <pthread.h>
#include "parsePGM.h"

#define HIST_SIZE 256
#define BLOCK_SIZE 1024 * 16 

// ruta de la imatge, cada productor obre el fitxer pel seu compte
char *img_path;
// posició del seguent bloc que s'ha de llegir
long next_offset;
// buffer circular
unsigned char **buffer;
int *sizes;
int buffer_size = 0;

int in = 0;
int out = 0;
int count = 0;
int active_producers = 0;
int producers_finished = 0;

unsigned long global_hist[HIST_SIZE] = {0};

// mutex i variables de condicio
pthread_mutex_t offset_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t buf_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t hist_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t not_full = PTHREAD_COND_INITIALIZER;
pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER;

void *producer(void *arg) {
    // cada productor te el seu propi descriptor del fitxer
    int fd = open(img_path, O_RDONLY);

    while (1) {
        // agafem la posicio del seguent bloc i la movem endavant
        pthread_mutex_lock(&offset_mutex);
        long my_offset = next_offset;
        next_offset += BLOCK_SIZE;
        pthread_mutex_unlock(&offset_mutex);

        // llegim el bloc fora del mutex
        unsigned char *block = malloc(BLOCK_SIZE);
        int n = pread(fd, block, BLOCK_SIZE, my_offset);

        // si ja hem arribat al final sortim
        if (n <= 0) {
            free(block);
            break;
        }

        // posem el punter del bloc al buffer circular
        pthread_mutex_lock(&buf_mutex);
        while (count == buffer_size) {
            pthread_cond_wait(&not_full, &buf_mutex);
        }
        buffer[in] = block;
        sizes[in] = n;
        in = (in + 1) % buffer_size;
        count++;
        pthread_cond_signal(&not_empty);
        pthread_mutex_unlock(&buf_mutex);
    }

    close(fd);

    // aquest productor ja ha acabat.si és l'últim avisem els consumidors
    pthread_mutex_lock(&buf_mutex);
    active_producers--;
    if (active_producers == 0) {
        producers_finished = 1;
        pthread_cond_broadcast(&not_empty);
    }
    pthread_mutex_unlock(&buf_mutex);

    return NULL;
}

void *consumer(void *arg) {

    unsigned long local_hist[HIST_SIZE] = {0};

    while (1) {
        // agafem un bloc del buffer si n'hi ha
        pthread_mutex_lock(&buf_mutex);
        while (count == 0 && producers_finished == 0) {
            pthread_cond_wait(&not_empty, &buf_mutex);
        }
        // si el buffer es buit i ja no queden productors acabem
        if (count == 0 && producers_finished == 1) {
            pthread_mutex_unlock(&buf_mutex);
            break;
        }
        // afafo el punter del bloc 
        unsigned char *block = buffer[out];
        int n = sizes[out];
        out = (out + 1) % buffer_size;
        count--;
        pthread_cond_signal(&not_full);
        pthread_mutex_unlock(&buf_mutex);

        // calculem l'histograma local fora del mutex per no bloquejar
        for (int i = 0; i < n; i++) {
            local_hist[block[i]]++;
        }
        free(block);
    }

    // sumem el resultat local al global al final
    pthread_mutex_lock(&hist_mutex);
    for (int i = 0; i < HIST_SIZE; i++) {
        global_hist[i] += local_hist[i];
    }
    pthread_mutex_unlock(&hist_mutex);

    return NULL;
}

int main(int argc, char *argv[]) {
    if (argc != 6) {
        printf("Us: %s imatge.pgm histograma.txt N_producers N_consumers sizeBuffer\n", argv[0]);
        return 1;
    }

    int n_prod = atoi(argv[3]);
    int n_cons = atoi(argv[4]);
    buffer_size = atoi(argv[5]);

    // llegim capcalera i ens saltem els primers bytes per anar directe als pixels
    int width, height, maxval;
    long header = parse_pgm_header(argv[1], &width, &height, &maxval);
    if (header < 0) return 1;

    img_path = argv[1];
    next_offset = header;
    active_producers = n_prod;
    buffer = malloc(buffer_size * sizeof(unsigned char *));
    sizes = malloc(buffer_size * sizeof(int));

    // creem productors i consumidors
    pthread_t prod[n_prod], cons[n_cons];
    for (int i = 0; i < n_prod; i++) pthread_create(&prod[i], NULL, producer, NULL);
    for (int i = 0; i < n_cons; i++) pthread_create(&cons[i], NULL, consumer, NULL);

    // esperem que acabin tots
    for (int i = 0; i < n_prod; i++) pthread_join(prod[i], NULL);
    for (int i = 0; i < n_cons; i++) pthread_join(cons[i], NULL);

    // escrivim l'histograma final
    FILE *out_f = fopen(argv[2], "w");
    for (int i = 0; i <= maxval; i++) {
        fprintf(out_f, "%d,%lu\n", i, global_hist[i]);
    }

    // netegem memoria i fitxers
    fclose(out_f);
    free(buffer);
    free(sizes);
    return 0;
}