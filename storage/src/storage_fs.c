#include "storage.h"
#pragma GCC diagnostic ignored "-Wformat-truncation"
// Variables internas del FS
static char path_files[PATH_MAX];
static char path_physical[PATH_MAX];
static char path_bitmap[PATH_MAX];
static char path_superbloque[PATH_MAX];

t_config* blocks_hash_config = NULL;
char* path_hash_index = NULL;

int block_size = 0;
int blocks_count = 0; 

char* obtener_nombre_bloque(int numero) {
    return string_from_format("block%04d", numero);
}
char* calcular_md5_bloque(void* datos, int size) {
    return crypto_md5(datos, size); 
}
// Helper para crear carpetas recursivas (ej: /a/b/c)
void mkdir_recursive(const char *path) {
    char tmp[PATH_MAX];
    char *p = NULL;
    size_t len;
    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    if (tmp[len - 1] == '/') tmp[len - 1] = 0;
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0; mkdir(tmp, 0777); *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

// 1. INICIALIZACIÓN
void storage_fs_init(char* punto_montaje_cfg, t_log* logger) {

    // 1. Definimos rutas
    snprintf(path_files, PATH_MAX, "%s/files", punto_montaje_cfg);
    snprintf(path_physical, PATH_MAX, "%s/physical_blocks", punto_montaje_cfg);
    snprintf(path_bitmap, PATH_MAX, "%s/bitmap.bin", punto_montaje_cfg);
    snprintf(path_superbloque, PATH_MAX, "%s/superblock.config", punto_montaje_cfg);
    path_hash_index = string_from_format("%s/blocks_hash_index.config", punto_montaje_cfg);

    int fresh = 0;
    char* fresh_prop = config_get_string_value(config_storage, "FRESH_START");
    
    if (fresh_prop != NULL) {
        if (strcmp(fresh_prop, "TRUE") == 0 || 
            strcmp(fresh_prop, "true") == 0 || 
            strcmp(fresh_prop, "1") == 0) {
            fresh = 1;
        }
    }

    // 2. LIMPIEZA (Ahora sí entra si fresh pasó a 1)
    if (fresh) {
        log_warning(logger, "FRESH_START detectado: Limpiando FS...");
        
        char cmd[PATH_MAX * 10];
        // Borramos carpetas de datos y archivos administrativos generados
        // OJO: NO borramos superblock.config
        snprintf(cmd, sizeof(cmd), "rm -rf %s %s %s %s", 
                 path_files, path_physical, path_bitmap, path_hash_index);
        
        int ret = system(cmd);
        if(ret != 0) log_warning(logger, "Warning: No se pudo limpiar el FS previo.");
    }

    // 3. LECTURA DEL SUPERBLOQUE (Obligatorio según enunciado)
    if (access(path_superbloque, F_OK) == -1) {
        log_error(logger, "CRITICAL: No existe superblock.config en %s. No se puede iniciar.", path_superbloque);
        exit(EXIT_FAILURE); 
    }

    t_config* super_cfg = config_create(path_superbloque);
    if (!super_cfg) {
        log_error(logger, "No se pudo leer superblock.config");
        exit(EXIT_FAILURE);
    }

    // Leemos valores OBLIGATORIOS del archivo
    block_size = config_get_int_value(super_cfg, "BLOCK_SIZE");
    int fs_size = config_get_int_value(super_cfg, "FS_SIZE");
    
    if (block_size <= 0 || fs_size <= 0) {
        log_error(logger, "superblock.config tiene valores inválidos (<=0)");
        exit(EXIT_FAILURE);
    }

    blocks_count = fs_size / block_size;
    config_destroy(super_cfg);

    log_info(logger, "FS Configurado: BlockSize=%d, Blocks=%d", block_size, blocks_count);

    // 4. CREACIÓN DE ESTRUCTURAS DE DIRECTORIOS
    mkdir_recursive(punto_montaje_cfg);
    mkdir_recursive(path_files);
    mkdir_recursive(path_physical);

    // 5. BITMAP
    int fd = open(path_bitmap, O_RDWR | O_CREAT, 0666);
    if (fd == -1) { log_error(logger, "Error abriendo bitmap"); exit(1); }
    
    size_t size_bytes = blocks_count / 8;
    if (blocks_count % 8 != 0) size_bytes++; 

    ftruncate(fd, size_bytes);
    
    void* map = mmap(NULL, size_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    g_bitmap = bitarray_create_with_mode((char*)map, size_bytes, LSB_FIRST);

    // Si es FRESH_START, hay que inicializar cosas
    if (fresh) {
        // A. Limpiar bits (todo libre)
        for(int i=0; i<bitarray_get_max_bit(g_bitmap); i++) bitarray_clean_bit(g_bitmap, i);
        msync(g_bitmap->bitarray, g_bitmap->size, MS_SYNC);

        // --- CREACIÓN DEL INITIAL FILE ---
        // 1. Crear Bloque Físico 0
        char p0[PATH_MAX]; snprintf(p0, PATH_MAX, "%s/block0000.dat", path_physical);
        FILE* f = fopen(p0, "wb");
        if (f) {
            void* buffer_ceros = malloc(block_size);
            memset(buffer_ceros, '0', block_size); // LLENAR CON CARACTER '0'
            fwrite(buffer_ceros, 1, block_size, f);
            free(buffer_ceros);
            fclose(f);
        } else {
            log_error(logger, "Error crítico creando block0000.dat");
        }
        
        // Marcar bloque 0 como ocupado
        bitarray_set_bit(g_bitmap, 0); 

        // 2. Crear Estructura Lógica
        char path_init[PATH_MAX];
        snprintf(path_init, PATH_MAX, "%s/initial_file/BASE", path_files);
        mkdir_recursive(path_init);

        char path_logic[PATH_MAX];
        snprintf(path_logic, PATH_MAX, "%s/logical_blocks", path_init);
        mkdir_recursive(path_logic);

        // 3. Crear Metadata (ESTADO=WORK_IN_PROGRESS)
        char path_meta[PATH_MAX];
        snprintf(path_meta, PATH_MAX, "%s/metadata.config", path_init);
        FILE* f_meta = fopen(path_meta, "w");
        if(f_meta) {
            fprintf(f_meta, "TAMAÑO=%d\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[0]\n", block_size);
            fclose(f_meta);
        }

        // 4. Crear Hardlink (Lógico 0 -> Físico 0)
        char l0[PATH_MAX]; snprintf(l0, PATH_MAX, "%s/0.dat", path_logic);
        link(p0, l0);

        log_info(logger, "FRESH START: initial_file:BASE creado correctamente.");
    }
    else {
        // Si NO es fresh start, chequeamos integridad mínima del bloque 0
        char p0[PATH_MAX]; snprintf(p0, PATH_MAX, "%s/block0000.dat", path_physical);
        if (access(p0, F_OK) == -1) {
             // Si falta, lo regeneramos para no romper el FS
             FILE* f = fopen(p0, "wb");
             void* ceros = malloc(block_size);
             memset(ceros, '0', block_size);
             fwrite(ceros, 1, block_size, f);
             free(ceros); fclose(f);
             bitarray_set_bit(g_bitmap, 0);
             log_warning(logger, "Recuperado block0000.dat faltante.");
        }
    }

    // 6. HASH INDEX
    if (access(path_hash_index, F_OK) == -1 || fresh) { 
        FILE* f = fopen(path_hash_index, "w");
        fclose(f);
    }
    blocks_hash_config = config_create(path_hash_index);
    
    log_info(logger, "FS Inicializado Correctamente.");
}

// Helper para retardos
void aplicar_retardo_operacion() {
    int t = config_get_int_value(config_storage, "RETARDO_OPERACION");
    if (t > 0) usleep(t * 1000);
}
void aplicar_retardo_acceso_bloque() {
    int t = config_get_int_value(config_storage, "RETARDO_ACCESO_BLOQUE");
    if (t > 0) usleep(t * 1000);
}

// 2. CREACION DE ARCHIVO
int crear_file_tag(const char* nombre_file, const char* tag, int query_id) {
    aplicar_retardo_operacion();
    char path[PATH_MAX];
    snprintf(path, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);

    if (access(path, F_OK) == 0) {
        log_error(logger_storage, "Error: El archivo %s:%s ya existe", nombre_file, tag);
        return -1;
    }

    mkdir_recursive(path); // Crea la carpeta del Tag
    
    char meta[PATH_MAX]; snprintf(meta, PATH_MAX, "%s/metadata.config", path);
    FILE* f = fopen(meta, "w");
    if (f) {
        fprintf(f, "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");
        fclose(f);
    }
    
    char logic[PATH_MAX]; snprintf(logic, PATH_MAX, "%s/logical_blocks", path);
    mkdir_recursive(logic); // Crea carpeta logical_blocks
    
    log_info(logger_storage, "##Query %d - File Creado %s:%s", query_id, nombre_file, tag);
    return 0;
}

// 3. TRUNCAR (Agrandar o achicar)
int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size, int query_id) {
    aplicar_retardo_operacion();
    char path_base[PATH_MAX];
    snprintf(path_base, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    
    char meta[PATH_MAX]; snprintf(meta, PATH_MAX, "%s/metadata.config", path_base);
    if(access(meta, F_OK) == -1) {
        log_error(logger_storage, "##Query %d - Tag no existe %s:%s", query_id, nombre_file, tag);
        return -1; 
    }
    pthread_mutex_lock(&mutex_metada);
    t_config* cfg = config_create(meta);
    int act = config_get_int_value(cfg, "TAMAÑO");
    int b_act = (act + block_size - 1) / block_size;
    int b_new = (new_size + block_size - 1) / block_size;

    char log_dir[PATH_MAX]; snprintf(log_dir, PATH_MAX, "%s/logical_blocks", path_base);
    char phys0[PATH_MAX]; snprintf(phys0, PATH_MAX, "%s/block0000.dat", path_physical);

    // AGRANDAR
    if (b_new > b_act) {
        for(int i=b_act; i<b_new; i++) {
            char p_link[PATH_MAX]; snprintf(p_link, PATH_MAX, "%s/%d.dat", log_dir, i);
            link(phys0, p_link);
            
            
            log_info(logger_storage, "##Query %d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico 0", 
                     query_id, nombre_file, tag, i);
        }
    }
    // ACHICAR
    else if (b_new < b_act) {
        for(int i=b_act-1; i>=b_new; i--) {
            char p_link[PATH_MAX]; snprintf(p_link, PATH_MAX, "%s/%d.dat", log_dir, i);
            
            // 1. Identificar bloque físico antes de borrar para saber si hay que liberarlo
            struct stat st_log;
            if (stat(p_link, &st_log) == 0) {
                int id_fisico = -1;
                for(int k=0; k<blocks_count; k++) {
                    char p_phys_temp[PATH_MAX];
                    snprintf(p_phys_temp, PATH_MAX, "%s/block%04d.dat", path_physical, k);
                    struct stat st_phys;
                    if(stat(p_phys_temp, &st_phys) == 0 && st_phys.st_ino == st_log.st_ino) {
                        id_fisico = k;
                        break;
                    }
                }

                // 2. Borrar Link
                unlink(p_link);
                
                log_info(logger_storage, "##Query %d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico %d", 
                         query_id, nombre_file, tag, i, id_fisico);

                // 3. Verificar si podemos liberar el Bloque Físico
                if (id_fisico > 0) {
                    char p_phys_check[PATH_MAX];
                    snprintf(p_phys_check, PATH_MAX, "%s/block%04d.dat", path_physical, id_fisico);
                    struct stat st_check;
                    // Si st_nlink == 1, SOLO queda el archivo físico en physical_blocks
                    if (stat(p_phys_check, &st_check) == 0 && st_check.st_nlink == 1) {
                        pthread_mutex_lock(&mutex_bitmap);
                        bitarray_clean_bit(g_bitmap, id_fisico);
                        msync(g_bitmap->bitarray, g_bitmap->size, MS_SYNC);
                        pthread_mutex_unlock(&mutex_bitmap);
                        
                        
                        log_info(logger_storage, "##Query %d - Bloque Físico Liberado - Número de Bloque: %d", query_id, id_fisico);
                    }
                }
            }
        }
    }

    char** bloques_str = config_get_array_value(cfg, "BLOCKS");
    int len_old = 0;
    while(bloques_str && bloques_str[len_old]) len_old++;

    char* nueva_lista = string_new();
    string_append(&nueva_lista, "[");

    for (int i = 0; i < b_new; i++) {
        if (i > 0) string_append(&nueva_lista, ",");
        if (i < len_old) {
            string_append(&nueva_lista, bloques_str[i]);
        } else {
            string_append(&nueva_lista, "0");
        }
    }
    string_append(&nueva_lista, "]");

    config_set_value(cfg, "TAMAÑO", string_itoa(new_size));
    config_set_value(cfg, "BLOCKS", nueva_lista);
    config_save(cfg);
    config_destroy(cfg);
    pthread_mutex_unlock(&mutex_metada);
    free(nueva_lista);

    log_info(logger_storage, "##Query %d - File Truncado %s:%s - Tamaño: %ld", query_id, nombre_file, tag, new_size);
    return 0;
}

// 4. ESCRIBIR BLOQUE 
int escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos, int query_id) {
    aplicar_retardo_acceso_bloque();

    //VALIDACIÓN DE COMMIT
    char path_meta_check[PATH_MAX]; 
    snprintf(path_meta_check, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);
    
    t_config* cfg_check = config_create(path_meta_check);
    
    // Si no existe el config, algo raro pasa (archivo no existe), devolvemos error
    if (!cfg_check) {
        log_error(logger_storage, "Error WRITE: No existe metadata para %s:%s", nombre_file, tag);
        return -1;
    }

    char* estado = config_get_string_value(cfg_check, "ESTADO");
    // Si dice COMMITED, prohibimos escribir
    if (estado && strcmp(estado, "COMMITED") == 0) {
        log_error(logger_storage, "Error WRITE: El archivo %s:%s está COMMITED y no se puede modificar", nombre_file, tag);
        config_destroy(cfg_check);
        return -1;
    }
    config_destroy(cfg_check);

    // 1. Reservar Físico
    int libre = -1;

    pthread_mutex_lock(&mutex_bitmap);
    for(int i=0; i<blocks_count; i++) {
        if(!bitarray_test_bit(g_bitmap, i)) {
            bitarray_set_bit(g_bitmap, i);
            msync(g_bitmap->bitarray, g_bitmap->size, MS_SYNC);
            libre = i;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_bitmap);
    
    if(libre == -1) {
        log_error(logger_storage, "SIN ESPACIO EN DISCO");
        return -1;
    }
    log_info(logger_storage, "##Query %d - Bloque Físico Reservado - Número de Bloque: %d", query_id, libre);

    // 2. Escribimos DATOS
    char p_phys[PATH_MAX]; snprintf(p_phys, PATH_MAX, "%s/block%04d.dat", path_physical, libre);
    FILE* f = fopen(p_phys, "wb");
    fwrite(datos, 1, block_size, f);
    fclose(f);

    // 3. Actualizamos HARDLINK
    char p_log[PATH_MAX]; snprintf(p_log, PATH_MAX, "%s/%s/%s/logical_blocks/%d.dat", 
                                  path_files, nombre_file, tag, nro_pag);
    unlink(p_log);
    link(p_phys, p_log);
    
    //4. ACTUALIZAR METADATA
    char path_meta[PATH_MAX]; 
    snprintf(path_meta, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);
    pthread_mutex_lock(&mutex_metada);
    
    t_config* cfg = config_create(path_meta);
    if (cfg) {
        char** bloques_str = config_get_array_value(cfg, "BLOCKS");
        int len = 0; while(bloques_str && bloques_str[len]) len++;

        // Reconstruimos lista reemplazando el índice nro_pag
        char* nueva_lista = string_new();
        string_append(&nueva_lista, "[");
        
        for (int i = 0; i < len; i++) {
            if (i > 0) string_append(&nueva_lista, ",");
            
            if (i == nro_pag) {
                char* num = string_itoa(libre);
                string_append(&nueva_lista, num);
                free(num);
            } else {
                string_append(&nueva_lista, bloques_str[i]);
            }
        }
        string_append(&nueva_lista, "]");
        
        config_set_value(cfg, "BLOCKS", nueva_lista);
        config_save(cfg);
        config_destroy(cfg);
        free(nueva_lista);
    
    }
    pthread_mutex_unlock(&mutex_metada);
    
    log_info(logger_storage, "##Query %d - Bloque Lógico Escrito %s:%s - Número de Bloque: %d", 
             query_id, nombre_file, tag, nro_pag);

    return 0;
}

// 5. LEER BLOQUE
void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag, int query_id) {
    aplicar_retardo_acceso_bloque();

    char path_meta[PATH_MAX]; 
    snprintf(path_meta, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);

    t_config* cfg = config_create(path_meta);
    if (cfg) {
        int tam = config_get_int_value(cfg, "TAMAÑO");
        int max_bloques = (tam + block_size - 1) / block_size;
        config_destroy(cfg);

        if (nro_pag >= max_bloques) {
            log_error(logger_storage, "Error READ: Pagina %d fuera de limite (Max %d)", nro_pag, max_bloques);
            return NULL; // Devolvemos NULL para indicar error
        }
    } else {
        return NULL; // No existe archivo
    }

    void* buf = calloc(1, block_size);
    char p[PATH_MAX]; 
    snprintf(p, PATH_MAX, "%s/%s/%s/logical_blocks/%d.dat", path_files, nombre_file, tag, nro_pag);
    
    FILE* f = fopen(p, "rb");
    if(f) {
        fread(buf, 1, block_size, f);
        fclose(f);
    }
    log_info(logger_storage, "##Query %d - Bloque Lógico Leído %s:%s - Número de Bloque: %d", query_id, nombre_file, tag, nro_pag);
    return buf;
}

int crear_tag(char* f_orig, char* t_orig, char* t_dest, int query_id) {
    aplicar_retardo_operacion();
    
    char path_file[PATH_MAX];
    snprintf(path_file, PATH_MAX, "%s/%s", path_files, f_orig);

    char path_src[PATH_MAX];
    snprintf(path_src, PATH_MAX, "%s/%s/%s", path_files, f_orig, t_orig);
    
    char path_dst[PATH_MAX];
    snprintf(path_dst, PATH_MAX, "%s/%s/%s", path_files, f_orig, t_dest);
    
    if (access(path_file, F_OK) != 0) {
        log_error(logger_storage, "Error TAG: File %s inexistente", f_orig);
        return -1;
    }

    if (access(path_src, F_OK) != 0) {
        log_error(logger_storage, "Error TAG: Tag origen %s:%s inexistente", f_orig, t_orig);
        return -1;
    }

    if (access(path_dst, F_OK) == 0) {
        log_error(logger_storage, "Error TAG: Tag destino %s:%s ya existe", f_orig, t_dest);
        return -1;
    }

    // Crear estructura destino
    mkdir_recursive(path_dst);
    char path_log_dst[PATH_MAX]; snprintf(path_log_dst, PATH_MAX, "%s/logical_blocks", path_dst);
    mkdir_recursive(path_log_dst);

    // 1. COPIAR METADATA (Copiamos el archivo texto plano)
    char meta_src[PATH_MAX]; snprintf(meta_src, PATH_MAX, "%s/metadata.config", path_src);
    char meta_dst[PATH_MAX]; snprintf(meta_dst, PATH_MAX, "%s/metadata.config", path_dst);
    
    FILE* fsrc = fopen(meta_src, "r");
    if (!fsrc) {
        log_error(logger_storage, "TAG: metadata origen no encontrada");
        return -1;
    }
    FILE* fdst = fopen(meta_dst, "w");
    if (!fdst) {
        log_error(logger_storage, "TAG: No se pudo crear metadata destino");
        fclose(fsrc);
        return -1;
    }
        char buffer[1024];
        while (fgets(buffer, sizeof(buffer), fsrc)) {
            if (strncmp(buffer, "ESTADO=", 7) == 0) {
                fprintf(fdst, "ESTADO=WORK_IN_PROGRESS\n");
            } else {
                fputs(buffer, fdst);
            }
        }

        fclose(fsrc);
        fclose(fdst);

    // 2. COPIAR BLOQUES LÓGICOS (Crear nuevos Hard Links)
    char path_log_src[PATH_MAX]; snprintf(path_log_src, PATH_MAX, "%s/logical_blocks", path_src);
    
    DIR* d = opendir(path_log_src);
    if (!d) {
        log_error(logger_storage, "TAG: No se pudo abrir logical_blocks origen");
        return -1;
    }
    struct dirent* ent;
     while ((ent = readdir(d)) != NULL) {
        if (ent->d_type == DT_REG) {
            char src_file[PATH_MAX];
            snprintf(src_file, PATH_MAX, "%s/%s", path_log_src, ent->d_name);

            char dst_file[PATH_MAX];
            snprintf(dst_file, PATH_MAX, "%s/%s", path_log_dst, ent->d_name);

            if (link(src_file, dst_file) != 0) {
                log_error(logger_storage, "TAG: Error creando hardlink %s → %s", src_file, dst_file);
            }
        }
    }
    closedir(d);

    log_info(logger_storage, "##Query %d - Tag creado %s:%s", query_id, f_orig, t_dest);
    return 0;
}

void eliminar_tag(char* nombre_file, char* tag, int query_id) {
    aplicar_retardo_operacion();
    char path_tag[PATH_MAX];
    snprintf(path_tag, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    
    if (access(path_tag, F_OK) == -1) return; // Ya no existe

    // 1. Borrar contenido de logical_blocks
    char path_logical[PATH_MAX];
    snprintf(path_logical, PATH_MAX, "%s/logical_blocks", path_tag);
    
    DIR* d = opendir(path_logical);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) { // Si es archivo regular
                char file_path[PATH_MAX];
                snprintf(file_path, PATH_MAX, "%s/%s", path_logical, ent->d_name);
                unlink(file_path); // Borrar hardlink
                // Nota: Acá iría la lógica de liberar bit si nlink == 0
            }
        }
        closedir(d);
    }
    rmdir(path_logical); // Borrar carpeta vacía

    // 2. Borrar metadata
    char path_meta[PATH_MAX];
    snprintf(path_meta, PATH_MAX, "%s/metadata.config", path_tag);
    unlink(path_meta);

    // 3. Borrar carpeta del tag
    rmdir(path_tag);

    log_info(logger_storage, "##Query %d - Tag Eliminado %s:%s", query_id, nombre_file, tag);
}
int marcar_commit(char* nombre_file, char* tag, int query_id) {
    aplicar_retardo_operacion();
    
    char path_tag[PATH_MAX];
    snprintf(path_tag, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    
    char path_meta[PATH_MAX]; 
    snprintf(path_meta, PATH_MAX, "%s/metadata.config", path_tag);

    // Si no existe metadata, abortamos
    if (access(path_meta, F_OK) == -1) return -1;

    char path_logical[PATH_MAX]; 
    snprintf(path_logical, PATH_MAX, "%s/logical_blocks", path_tag);

    DIR* d = opendir(path_logical);
    if (!d) return -1;

    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_type == DT_REG) {
            char p_log[PATH_MAX]; 
            snprintf(p_log, PATH_MAX, "%s/%s", path_logical, ent->d_name);
            
            struct stat st_log;
            stat(p_log, &st_log);
            
            int id_fisico_actual = -1;
            char nombre_fisico_actual[50] = "UNKNOWN";

            for(int i=0; i<blocks_count; i++) {
                char p_phys_temp[PATH_MAX];
                snprintf(p_phys_temp, PATH_MAX, "%s/block%04d.dat", path_physical, i);
                struct stat st_phys;
                if(stat(p_phys_temp, &st_phys) == 0) {
                    if (st_phys.st_ino == st_log.st_ino) {
                        id_fisico_actual = i;
                        sprintf(nombre_fisico_actual, "block%04d", i);
                        break;
                    }
                }
            }

            FILE* f = fopen(p_log, "rb");
            if (!f) continue;
            void* buffer = malloc(block_size);
            fread(buffer, 1, block_size, f);
            fclose(f);

            char* hash = calcular_md5_bloque(buffer, block_size);
            free(buffer);

            if (config_has_property(blocks_hash_config, hash)) {
                char* block_existente_nombre = config_get_string_value(blocks_hash_config, hash);
                
                // Si el bloque físico actual NO es el que ya existe en la hash table
                if (strcmp(nombre_fisico_actual, block_existente_nombre) != 0) {
                    
                    char p_fisico_destino[PATH_MAX];
                    snprintf(p_fisico_destino, PATH_MAX, "%s/%s.dat", path_physical, block_existente_nombre);

                    log_info(logger_storage, "##Query %d - %s:%s Bloque Lógico %s se reasigna de %s a %s (Deduplicación)", 
                             query_id, nombre_file, tag, ent->d_name, nombre_fisico_actual, block_existente_nombre);

                    // A. Cambiar Hardlink en File System
                    unlink(p_log);
                    link(p_fisico_destino, p_log);

                    // B. Liberar Bloque Físico Anterior (Bitmap)
                    if (id_fisico_actual != -1) {
                        pthread_mutex_lock(&mutex_bitmap);
                        bitarray_clean_bit(g_bitmap, id_fisico_actual);
                        msync(g_bitmap->bitarray, g_bitmap->size, MS_SYNC); 
                        pthread_mutex_unlock(&mutex_bitmap);
                        
                        log_info(logger_storage, "##Query %d - Bloque Físico Liberado - Número de Bloque: %d", query_id, id_fisico_actual);
                    }
                    
                    int id_nuevo_bloque = atoi(block_existente_nombre + 5); 

                    pthread_mutex_lock(&mutex_metada);
                    
                    t_config* cfg_update = config_create(path_meta);
                    if (cfg_update) {
                        char** bloques_str = config_get_array_value(cfg_update, "BLOCKS");
                        
                        // Calcular longitud del array
                        int len = 0; 
                        while(bloques_str && bloques_str[len]) len++;

                        // 3. Reconstruir el string de la lista BLOCKS=[...]
                        char* nueva_lista = string_new();
                        string_append(&nueva_lista, "[");
                        
                        // El nombre del archivo lógico es su índice (ej: "0.dat" -> index 0)
                        int index_bloque_logico = atoi(ent->d_name);

                        for (int i = 0; i < len; i++) {
                            if (i > 0) string_append(&nueva_lista, ",");
                            
                            if (i == index_bloque_logico) {
                                // ACÁ PONEMOS EL NUEVO ID (el del bloque deduplicado)
                                char* num = string_itoa(id_nuevo_bloque);
                                string_append(&nueva_lista, num);
                                free(num);
                            } else {
                                // Dejamos el ID que ya estaba
                                string_append(&nueva_lista, bloques_str[i]);
                            }
                        }
                        string_append(&nueva_lista, "]");
                        
                        // 4. Guardar cambios
                        config_set_value(cfg_update, "BLOCKS", nueva_lista);
                        config_save(cfg_update);
                        
                        // Limpieza
                        config_destroy(cfg_update);
                        free(nueva_lista);
                    }
                    pthread_mutex_unlock(&mutex_metada);
                    // ---------------------------------------------------------
                }
            } 
            else {
                // Si el hash NO existe, lo registramos
                config_set_value(blocks_hash_config, hash, nombre_fisico_actual);
                config_save(blocks_hash_config); // Guardamos la tabla de hashes
            }
            free(hash);
        }
    }
    closedir(d);

    // 4. CAMBIAR ESTADO A COMMITED
    // También protegemos esto con mutex por las dudas
    pthread_mutex_lock(&mutex_metada);
    t_config* cfg = config_create(path_meta);
    if (cfg) {
        config_set_value(cfg, "ESTADO", "COMMITED");
        config_save(cfg);
        config_destroy(cfg);
    } else {
        pthread_mutex_unlock(&mutex_metada);
        return -1; 
    }
    pthread_mutex_unlock(&mutex_metada);
    
    log_info(logger_storage, "##Query %d - Commit de File:Tag %s:%s", query_id, nombre_file, tag);
    return 0;
}