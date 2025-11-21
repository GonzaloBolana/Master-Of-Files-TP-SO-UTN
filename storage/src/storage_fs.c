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
    char path_origen[PATH_MAX];
    char path_dest[PATH_MAX];
    char path_file[PATH_MAX];

    snprintf(path_origen, PATH_MAX, "%s/files/%s/%s", punto_montaje, file_origen, tag_origen);
    snprintf(path_dest, PATH_MAX, "%s/files/%s/%s", punto_montaje, file_origen, tag_dest);
    snprintf(path_file, PATH_MAX, "%s/files/%s", punto_montaje, file_origen);

    if (access(path_origen, F_OK) != 0) {
        log_error(logger_storage, "crear_tag: no existe el origen %s:%s", file_origen, tag_origen);
        return;
    }

    if (access(path_dest, F_OK) == 0) {
        log_warning(logger_storage, "crear_tag: destino ya existe %s:%s", file_origen, tag_dest);
        return;
    }

    /* Crear estructura de directorios destino */
    mkdir_recursive(punto_montaje);
    mkdir_recursive(path_file);
    mkdir_recursive(path_dest);

    /* Copiar metadata: mantener el resto pero forzar ESTADO=WORK_IN_PROGRESS */
    char meta_orig[PATH_MAX], meta_dest[PATH_MAX];
    snprintf(meta_orig, PATH_MAX, "%s/metadata.config", path_origen);
    snprintf(meta_dest, PATH_MAX, "%s/metadata.config", path_dest);

    FILE* mo = fopen(meta_orig, "r");
    if (mo) {
        FILE* md = fopen(meta_dest, "w");
        if (!md) {
            log_error(logger_storage, "crear_tag: no se puede crear metadata destino %s: %s", meta_dest, strerror(errno));
            fclose(mo);
            return;
        }
        char line[1024];
        int wrote_estado = 0;
        while (fgets(line, sizeof(line), mo)) {
            if (strncmp(line, "ESTADO=", 7) == 0) {
                fprintf(md, "ESTADO=WORK_IN_PROGRESS\n");
                wrote_estado = 1;
            } else {
                fputs(line, md);
            }
        }
        if (!wrote_estado) fprintf(md, "ESTADO=WORK_IN_PROGRESS\n");
        fclose(mo);
        fclose(md);
    } else {
        /* Si no existe metadata de origen, crear una por defecto */
        FILE* md = fopen(meta_dest, "w");
        if (!md) {
            log_error(logger_storage, "crear_tag: no se puede crear metadata destino %s: %s", meta_dest, strerror(errno));
            return;
        }
        fprintf(md, "TAMANIO=0\nBLOCKS=[]\nESTADO=WORK_IN_PROGRESS\n");
        fclose(md);
    }

    /* Copiar logical_blocks: intentar crear hardlinks de los archivos regulares */
    /*char logical_origen[PATH_MAX], logical_dest[PATH_MAX];
    snprintf(logical_origen, PATH_MAX, "%s/logical_blocks", path_origen);
    snprintf(logical_dest, PATH_MAX, "%s/logical_blocks", path_dest);
    mkdir_recursive(logical_dest);

    DIR* d = opendir(logical_origen);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) {
                char src[PATH_MAX], dst[PATH_MAX];
                snprintf(src, PATH_MAX, "%s/%s", logical_origen, ent->d_name);
                snprintf(dst, PATH_MAX, "%s/%s", logical_dest, ent->d_name);
                if (link(src, dst) != 0) {
                    /* Si hardlink falla, hacer copia de bytes 
                    FILE* fs = fopen(src, "rb");
                    FILE* fd = fopen(dst, "wb");
                    if (!fs || !fd) {
                        log_error(logger_storage, "crear_tag: error copiando %s -> %s: %s", src, dst, strerror(errno));
                        if (fs) fclose(fs);
                        if (fd) fclose(fd);
                        continue;
                    }
                    char buf[4096];
                    size_t r;
                    while ((r = fread(buf, 1, sizeof(buf), fs)) > 0) fwrite(buf, 1, r, fd);
                    fclose(fs);
                    fclose(fd);
                }
            }
        }
        closedir(d);
    } else {
        /* No hay logical_blocks: está bien, puede ser un tag vacío 
        if (errno != ENOENT) {
            log_warning(logger_storage, "crear_tag: no se puede abrir logical_blocks origen %s: %s", logical_origen, strerror(errno));
        }
    }
    */
    log_info(logger_storage, "crear_tag: Copiado %s:%s -> %s:%s", file_origen, tag_origen, file_origen, tag_dest);
}
void marcar_commit(char* nombre_file, char* tag) {
    // Implementar lógica de COMMIT
    
    char dir_tag[PATH_MAX];
    char meta_path[PATH_MAX];

    snprintf(dir_tag, PATH_MAX, "%s/files/%s/%s", punto_montaje, nombre_file, tag);
    snprintf(meta_path, PATH_MAX, "%s/metadata.config", dir_tag);

    if (access(dir_tag, F_OK) != 0) {
        log_error(logger_storage, "marcar_commit: tag no existe %s:%s", nombre_file, tag);
        return;
    }

    // Leemos metadata existente (si la hay) para conservar tamaño y bloques
    size_t tam = 0;
    char blocks_line[4096] = "BLOCKS=[]";
    FILE* mf = fopen(meta_path, "r");
    if (mf) {
        char line[1024];
        while (fgets(line, sizeof(line), mf)) {
            if (strncmp(line, "TAMANIO=", 8) == 0 || strncmp(line, "TAMAÑO=", 7) == 0) {
                // parsear número (manejar TAMAÑO o TAMANIO)
                char* eq = strchr(line, '=');
                if (eq) tam = (size_t)atoll(eq + 1);
            } else if (strncmp(line, "BLOCKS=", 7) == 0) {
                snprintf(blocks_line, sizeof(blocks_line), "%s", line);
                // quitar newline
                size_t ln = strlen(blocks_line);
                if (ln > 0 && blocks_line[ln-1] == '\n') blocks_line[ln-1] = '\0';
            }
        }
        fclose(mf);
    }

    // Reescribir metadata con ESTADO=COMMITED
    FILE* wf = fopen(meta_path, "w");
    if (!wf) {
        log_error(logger_storage, "marcar_commit: no se puede escribir metadata %s", meta_path);
        return;
    }
    fprintf(wf, "TAMANIO=%zu\n%s\nESTADO=COMMITED\n", tam, blocks_line);
    fclose(wf);
    log_info(logger_storage, "marcar_commit: %s:%s marcado como COMMITED", nombre_file, tag);
    
    //log_warning(logger_storage, "Funcionalidad marcar_commit no implementada aún");
}

void eliminar_tag(char* nombre_file, char* tag) {
    // Implementar lógica de DELETE
   log_warning(logger_storage, "Funcionalidad eliminar_tag no implementada aún");
}

void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag) {
    // Implementar lógica de LEER BLOQUE
    char logical_path[PATH_MAX];
    snprintf(logical_path, PATH_MAX, "%s/files/%s/%s/logical_blocks/%06d.dat", punto_montaje, nombre_file, tag, nro_pag);

    void* buf = malloc(block_size);
    if (!buf) return NULL;

    if (access(logical_path, F_OK) != 0) {
        // si no existe el bloque, devolver ceros
        memset(buf, 0, block_size);
        log_warning(logger_storage, "leer_bloque_logico: bloque no existe %s:%s pag=%d -> devuelvo ceros", nombre_file, tag, nro_pag);
        return buf;
    }

    FILE* f = fopen(logical_path, "rb");
    if (!f) {
        free(buf);
        log_error(logger_storage, "leer_bloque_logico: no se puede abrir %s: %s", logical_path, strerror(errno));
        return NULL;
    }

    size_t r = fread(buf, 1, block_size, f);
    if (r < (size_t)block_size) {
        // si leyo menos, rellenar con ceros el resto
        memset((char*)buf + r, 0, block_size - r);
    }
    
    fclose(f);
    return buf;

    // log_warning(logger_storage, "Funcionalidad leer_bloque_logico no implementada aún");
    // return NULL;
}

void escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos) {
    // Implementar lógica de ESCRIBIR BLOQUE
    
    char dir_tag[PATH_MAX];
    char logical_dir[PATH_MAX];
    char logical_path[PATH_MAX];

    snprintf(dir_tag, PATH_MAX, "%s/files/%s/%s", punto_montaje, nombre_file, tag);
    snprintf(logical_dir, PATH_MAX, "%s/logical_blocks", dir_tag);
    snprintf(logical_path, PATH_MAX, "%s/%06d.dat", logical_dir, nro_pag);

    // Asegurarnos de que existan dirs
    mkdir_recursive(dir_tag);
    mkdir_recursive(logical_dir);

    // Si ya existe archivo lógico, lo reemplazamos por un nuevo bloque físico (copy-on-write)
    // Reservar bloque físico
    pthread_mutex_lock(&mutex_bitmap);
    int phys_index = reservar_bloque_fisico();
    if (phys_index < 0) {
        pthread_mutex_unlock(&mutex_bitmap);
        log_error(logger_storage, "escribir_bloque_logico: no hay bloques físicos libres");
        return;
    }
    // marcar bit como ocupado
    bitarray_set_bit(g_bitmap, phys_index);
    pthread_mutex_unlock(&mutex_bitmap);

    char phys_path[PATH_MAX];
    snprintf(phys_path, PATH_MAX, "%s/block%06d.dat", physical_dir, phys_index);

    // Crear/abrir archivo físico y escribir datos
    FILE* pf = fopen(phys_path, "wb");
    if (!pf) {
        // liberar bit si fallo
        pthread_mutex_lock(&mutex_bitmap);
        bitarray_clean_bit(g_bitmap, phys_index);
        pthread_mutex_unlock(&mutex_bitmap);

        log_error(logger_storage, "escribir_bloque_logico: no se puede crear físico %s: %s", phys_path, strerror(errno));
        return;
    }
    size_t w = fwrite(datos, 1, block_size, pf);
    fclose(pf);
    if (w != (size_t)block_size) {
        log_error(logger_storage, "escribir_bloque_logico: escritura incompleta en %s (w=%zu)", phys_path, w);
        // no hacemos unlink del archivo físico
    }

    // Reemplazar enlace lógico por el nuevo físico: primero unlink si existe, luego link
    if (access(logical_path, F_OK) == 0) {
        if (unlink(logical_path) != 0) {
            log_warning(logger_storage, "escribir_bloque_logico: no se pudo unlinkar %s: %s", logical_path, strerror(errno));
            // seguimos intentándolo de todos modos
        }
    }

    if (link(phys_path, logical_path) != 0) {
        log_error(logger_storage, "escribir_bloque_logico: no se pudo linkear %s -> %s : %s", phys_path, logical_path, strerror(errno));
        // En caso de error podemos liberar el bloque físico (opcional)
        pthread_mutex_lock(&mutex_bitmap);
        bitarray_clean_bit(g_bitmap, phys_index);
        pthread_mutex_unlock(&mutex_bitmap);
        return;
    }

    log_info(logger_storage, "escribir_bloque_logico: escrito %s:%s pag=%d -> phys block %d", nombre_file, tag, nro_pag, phys_index);

    // NOTA: no actualizamos metadata (TAMANIO/BLOCKS) acá — lo hace TRUNCATE/CREATE/COMMIT según tu diseño.
    //log_warning(logger_storage, "Funcionalidad escribir_bloque_logico no implementada aún");
}
