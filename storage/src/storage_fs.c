#include "storage.h"

static size_t FS_SIZE = 0;
static int BLOCKS_COUNT = 0;
static char bitmap_path[PATH_MAX];
static char physical_dir[PATH_MAX];
static char files_dir[PATH_MAX];
static int send_bytes_to_socket(int sockfd, void* buffer, size_t len);
static int mkdir_p(const char* path);


static int mkdir_p(const char* path) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    return mkdir(tmp, 0755);
}

int reservar_bloque_fisico() {
    //aplicar_retardos_operacion();
    for (int i = 0; i < BLOCKS_COUNT; ++i) {
        int bit = bitarray_test_bit(g_bitmap,i);
        if (bit == 0) {
            if (bitarray_test_bit(g_bitmap, i) == 1) {
                log_info(logger_storage, "## - Bloque Físico Reservado - Número de Bloque: %d", i);
                return i;
            }
        }
    }
    log_error(logger_storage, "No hay bloques libres para reservar");
    return -1;
}

int liberar_bloque_fisico(int index) {
    if (index < 0 || index >= BLOCKS_COUNT) return -1;
    bitarray_clean_bit(g_bitmap, index);
    if (bitarray_test_bit(g_bitmap, index) == 0) {
        log_info(logger_storage, "## - Bloque Físico Liberado - Número de Bloque: %d", index);
        return 0;
    }
    return -1;
}


static int send_bytes_to_socket(int sockfd, void* buffer, size_t len) {
    ssize_t sent = 0;
    char* data = (char*)buffer;
    while ((size_t)sent < len) {
        ssize_t r = send(sockfd, data + sent, len - sent, 0);
        if (r <= 0) return -1;
        sent += r;
    }
    return 0;
}

int send_block_size_on_handshake(int cliente_fd) {
    int bs_net = block_size;

    if (send(cliente_fd, &bs_net, sizeof(int), 0) <= 0) {
        log_error(logger_storage, "Error enviando BLOCK_SIZE al cliente");
        return -1;
    }
    log_info(logger_storage, "Enviado BLOCK_SIZE=%d al cliente", block_size);
    return 0;
}

void mkdir_recursive(const char *path) {
    char tmp[PATH_MAX];
    char *p = NULL;
    size_t len;

    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    if (tmp[len - 1] == '/')
        tmp[len - 1] = 0;

    for (p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

int crear_file_tag(const char* nombre_file, const char* tag) {
    char path_file[PATH_MAX];
    char path_tag[PATH_MAX];
    char path_metadata[PATH_MAX];
    char path_logical[PATH_MAX];

    snprintf(path_file, PATH_MAX, "%s/files/%s", punto_montaje, nombre_file);
    snprintf(path_tag, PATH_MAX, "%s/%s", path_file, tag);
    snprintf(path_metadata, PATH_MAX, "%s/metadata.config", path_tag);
    snprintf(path_logical, PATH_MAX, "%s/logical_blocks", path_tag);

    mkdir_recursive(punto_montaje);
    mkdir_recursive(path_file);
    mkdir_recursive(path_tag);
    mkdir_recursive(path_logical);

    printf("Intentando crear: %s\n", path_metadata);

    FILE* f = fopen(path_metadata, "w");
    if (f == NULL) {
        perror("Error al crear metadata.config");
        return -1;
    }

    fprintf(f, "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");
    fclose(f);

    printf("File %s:%s creado correctamente en %s\n", nombre_file, tag, path_tag);
    return 0;
}

int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size_bytes, int query_id) {
    //
    int blocks_needed = (int)((new_size_bytes + block_size - 1) / block_size);
    if (blocks_needed < 0) blocks_needed = 0;

    char dir_tag[PATH_MAX];
    snprintf(dir_tag, PATH_MAX, "%s/%s/%s", files_dir, nombre_file, tag);
    if (access(dir_tag, F_OK) != 0) {
        log_error(logger_storage, "##%d - Tag no existe %s:%s", query_id, nombre_file, tag);
        return -1;
    }
    char logical_dir[PATH_MAX];
    snprintf(logical_dir, PATH_MAX, "%s/logical_blocks", dir_tag);

    int current_blocks = 0;
    DIR* d = opendir(logical_dir);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) current_blocks++;
        }
        closedir(d);
    }

    if (blocks_needed > current_blocks) {
       
        for (int i = current_blocks; i < blocks_needed; ++i) {
            char logical_path[PATH_MAX], phys0[PATH_MAX];
            snprintf(logical_path, PATH_MAX, "%s/%06d.dat", logical_dir, i);
            snprintf(phys0, PATH_MAX, "%s/block%06d.dat", physical_dir, 0);
            if (link(phys0, logical_path) != 0) {
                log_error(logger_storage, "##%d - Error creando hardlink inicial %s -> %s", query_id, logical_path, phys0);
                return -1;
            }
            log_info(logger_storage, "##%d - Hard Link Agregado: %s -> %s", query_id, logical_path, phys0);
        }
    } else if (blocks_needed < current_blocks) {
        for (int i = current_blocks - 1; i >= blocks_needed; --i) {
            char logical_path[PATH_MAX];
            snprintf(logical_path, PATH_MAX, "%s/%06d.dat", logical_dir, i);
            if (access(logical_path, F_OK) == 0) {
                
                struct stat st;
                if (stat(logical_path, &st) == 0) {
                }
                if (unlink(logical_path) != 0) {
                    log_error(logger_storage, "##%d - Error unlink logical %s: %s", query_id, logical_path, strerror(errno));
                } else {
                    log_info(logger_storage, "##%d - Hard Link Eliminado: %s", query_id, logical_path);
                    
                }
            }
        }
    }

    
    char meta_path[PATH_MAX];
    snprintf(meta_path, PATH_MAX, "%s/metadata.config", dir_tag);
    FILE* mf = fopen(meta_path, "w");
    if (!mf) {
        log_error(logger_storage, "##%d - No se puede escribir metadata %s", query_id, meta_path);
        return -1;
    }
    fprintf(mf, "TAMANIO=%zu\nBLOCKS=[]\nESTADO=WORK_IN_PROGRESS\n", new_size_bytes);
    fclose(mf);

    log_info(logger_storage, "##%d - File Truncado %s:%s - Tamaño: %zu", query_id, nombre_file, tag, new_size_bytes);
    return 0;
}

void storage_fs_init(char* punto_montaje, int block_size, t_log* logger) {
    // Aquí iría la lógica de inicialización del FS (superbloque, bitmaps, etc.)
    log_info(logger, "Inicializando FS en %s con bloque de %d bytes", punto_montaje, block_size);
}

void crear_tag(char* file_origen, char* tag_origen, char* tag_dest) {
    // Implementar lógica de TAG
    log_warning(logger_storage, "Funcionalidad crear_tag no implementada aún");
}

void eliminar_tag(char* nombre_file, char* tag) {
    // Implementar lógica de DELETE
    log_warning(logger_storage, "Funcionalidad eliminar_tag no implementada aún");
}

void marcar_commit(char* nombre_file, char* tag) {
    // Implementar lógica de COMMIT
    log_warning(logger_storage, "Funcionalidad marcar_commit no implementada aún");
}

void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag) {
    // Implementar lógica de LEER BLOQUE
    log_warning(logger_storage, "Funcionalidad leer_bloque_logico no implementada aún");
    return NULL;
}

void escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos) {
    // Implementar lógica de ESCRIBIR BLOQUE
    log_warning(logger_storage, "Funcionalidad escribir_bloque_logico no implementada aún");
}
