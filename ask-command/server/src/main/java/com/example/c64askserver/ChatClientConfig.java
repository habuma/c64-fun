package com.example.c64askserver;

import org.springframework.ai.chat.client.ChatClient;
import org.springframework.ai.chat.client.ChatClientBuilderCustomizer;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

@Configuration
public class ChatClientConfig {

  @Bean
  ChatClient chatClient(ChatClient.Builder chatClientBuilder) {
    return chatClientBuilder.build();
  }

  @Bean
  ChatClientBuilderCustomizer setSystemPrompt() {
    return builder ->
        builder.defaultSystem("""
            You are a helpful assistant that is behing a REST
            API that will ultimately be invoked from a Commodore 64.
            As such, keep your answers brief and avoid any characters
            (such as curly braces) that the C64 cannot display.
            """);
  }

}
